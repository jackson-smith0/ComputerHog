#include <doctest/doctest.h>

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#include "core/io/gpx.hpp"
#include "core/record/fit.hpp"
#include "core/record/fit_scan.hpp"
#include "core/record/recorder.hpp"
#include "core/replay/replay.hpp"
#include "hal/mem_storage.hpp"

using namespace hog;

namespace {

std::vector<TrackPoint> load_synthetic() {
  std::ifstream in(std::string(HOG_FIXTURE_DIR) + "/synthetic_ride.gpx");
  std::stringstream ss;
  ss << in.rdbuf();
  return parse_gpx_track(ss.str());
}

std::optional<std::int64_t> no_clock() { return std::nullopt; }
std::optional<std::int64_t> fixed_clock() { return 1700000000; }

// Rides the synthetic ride from 0 to `until_s` with laps at 600 s and 1200 s and a manual
// pause from 300 s to 330 s.
void ride(RideEngine& e, Recorder& rec, Replay& r, int until_s) {
  e.start(0);
  for (int s = 0; s <= until_s; ++s) {
    const Millis t = s * 1000LL;
    if (s == 300) e.pause(t);
    if (s == 330) e.resume(t);
    r.advance_to(t, e);
    e.tick(t);
    if (s == 600 || s == 1200) e.lap(t);
    rec.on_tick(e, t);
  }
}

void save(const std::vector<std::uint8_t>& bytes, const char* name) {
  if (std::FILE* f = std::fopen((std::string(HOG_BUILD_DIR) + "/" + name).c_str(), "wb")) {
    std::fwrite(bytes.data(), 1, bytes.size(), f);
    std::fclose(f);
  }
}

}  // namespace

TEST_CASE("recorder: whole ride with laps and pauses") {
  MemStorage st;
  RideEngine e{UserProfile{}};
  Replay r{load_synthetic()};
  Recorder rec{st, no_clock};
  ride(e, rec, r, 1800);
  CHECK(rec.active());
  CHECK(st.exists("rides/current.fit"));
  e.stop(1800000);
  const auto path = rec.finish(e, 1800000);
  REQUIRE(path.has_value());
  CHECK_FALSE(rec.active());
  CHECK_FALSE(st.exists("rides/current.fit"));
  CHECK_FALSE(st.exists("rides/current.state"));
  CHECK(path->rfind("rides/", 0) == 0);
  CHECK(path->size() == std::string("rides/2024-01-01-000000.fit").size());

  const auto file = st.read(*path);
  REQUIRE(file.has_value());
  CHECK(fit_crc(*file) == 0);
  const FitScan scan = fit_scan(*file);
  CHECK(scan.complete);
  CHECK(scan.laps == 3);
  CHECK(scan.sessions == 1);
  CHECK(scan.activities == 1);
  // One record per running second. Auto-pause later backdates moving time by its 3 s delay,
  // so the seconds just before an auto-pause are recorded but not counted as moving.
  const auto moving_s = static_cast<int>(e.snapshot().moving_ms / 1000);
  const int extra = static_cast<int>(scan.records.size()) - moving_s;
  CHECK(extra >= 0);
  CHECK(extra <= 5);
  CHECK(scan.records.back().distance_m == doctest::Approx(e.snapshot().distance_m).epsilon(0.001));
  // Manual pause, then the replay's own stop (auto-pause): 2 stops and 2 restarts after the start.
  CHECK(scan.timer_starts == 3);
  CHECK(scan.timer_stops >= 3);
  save(*file, "recorded_ride.fit");
}

TEST_CASE("recorder: GNSS time names the file and stamps records") {
  MemStorage st;
  RideEngine e{UserProfile{}};
  Replay r{load_synthetic()};
  Recorder rec{st, fixed_clock};
  ride(e, rec, r, 60);
  e.stop(60000);
  const auto path = rec.finish(e, 60000);
  REQUIRE(path.has_value());
  const auto scan = fit_scan(*st.read(*path));
  REQUIRE_FALSE(scan.records.empty());
  // The fixture's GNSS time wins over the host clock, and record times follow ride time.
  const std::int64_t first = scan.records.front().unix_s;
  CHECK(first != 1700000000);
  CHECK(scan.records.back().unix_s - first == 60);
  CHECK(*path == "rides/" + fit_file_name(first) );
}

TEST_CASE("recorder: no GNSS time falls back to the host clock") {
  MemStorage st;
  RideEngine e{UserProfile{}};
  Recorder rec{st, fixed_clock};
  e.start(0);
  for (int s = 0; s <= 20; ++s) {
    e.on_power({s * 1000LL, 180, std::nullopt});
    e.tick(s * 1000LL);
    rec.on_tick(e, s * 1000LL);
  }
  e.stop(20000);
  const auto path = rec.finish(e, 20000);
  REQUIRE(path.has_value());
  CHECK(*path == "rides/2023-11-14-221320.fit");
  const auto scan = fit_scan(*st.read(*path));
  CHECK(scan.records.front().unix_s == 1700000000);
}

TEST_CASE("recorder: power cut mid-ride is recovered with at most 10 s lost") {
  MemStorage st;
  {
    RideEngine e{UserProfile{}};
    Replay r{load_synthetic()};
    Recorder rec{st, no_clock};
    ride(e, rec, r, 905);
  }
  st.power_cut();
  REQUIRE(st.exists("rides/current.fit"));
  // Something partial after the last sync must not break recovery.
  const std::uint8_t junk[] = {0x02, 0x11, 0x22};
  st.append("rides/current.fit", junk);

  Recorder rec{st, no_clock};
  const auto path = rec.recover();
  REQUIRE(path.has_value());
  CHECK_FALSE(st.exists("rides/current.fit"));
  CHECK_FALSE(st.exists("rides/current.state"));
  const auto file = *st.read(*path);
  CHECK(fit_crc(file) == 0);
  const auto scan = fit_scan(file);
  CHECK(scan.complete);
  CHECK(scan.laps == 2);  // the 600 s lap and the final one
  CHECK(scan.sessions == 1);
  REQUIRE_FALSE(scan.records.empty());
  const std::int64_t last = scan.records.back().unix_s - scan.records.front().unix_s;
  CHECK(last >= 895);
  CHECK(last <= 905);
  CHECK(scan.session_distance_m == doctest::Approx(scan.records.back().distance_m).epsilon(0.01));
  save(file, "recovered_ride.fit");
}

TEST_CASE("recorder: recovery without the state file uses the records") {
  MemStorage st;
  {
    RideEngine e{UserProfile{}};
    Replay r{load_synthetic()};
    Recorder rec{st, no_clock};
    ride(e, rec, r, 700);
  }
  st.power_cut();
  st.remove("rides/current.state");
  Recorder rec{st, no_clock};
  const auto path = rec.recover();
  REQUIRE(path.has_value());
  const auto scan = fit_scan(*st.read(*path));
  CHECK(fit_crc(*st.read(*path)) == 0);
  CHECK(scan.complete);
  CHECK(scan.laps == 2);
  CHECK(scan.session_distance_m == doctest::Approx(scan.records.back().distance_m).epsilon(0.01));
}

TEST_CASE("recorder: nothing to recover, and discard removes the ride") {
  MemStorage st;
  Recorder rec{st, no_clock};
  CHECK_FALSE(rec.recover().has_value());

  RideEngine e{UserProfile{}};
  Replay r{load_synthetic()};
  ride(e, rec, r, 30);
  CHECK(st.exists("rides/current.fit"));
  rec.discard();
  CHECK_FALSE(rec.active());
  CHECK_FALSE(st.exists("rides/current.fit"));
  CHECK_FALSE(st.exists("rides/current.state"));
  CHECK(st.list("rides").empty());
}

TEST_CASE("recorder: a second ride with the same start second gets its own name") {
  MemStorage st;
  for (int i = 0; i < 2; ++i) {
    RideEngine e{UserProfile{}};
    Recorder rec{st, fixed_clock};
    e.start(0);
    for (int s = 0; s <= 5; ++s) {
      e.tick(s * 1000LL);
      rec.on_tick(e, s * 1000LL);
    }
    e.stop(5000);
    REQUIRE(rec.finish(e, 5000).has_value());
  }
  CHECK(st.list("rides") == std::vector<std::string>{"2023-11-14-221320-2.fit", "2023-11-14-221320.fit"});
}

namespace {

// Storage that can be told to fail saves (write_atomic outside current.*) or appends.
class FlakyStorage : public MemStorage {
 public:
  bool fail_saves = false;
  bool fail_appends = false;
  bool append(std::string_view path, std::span<const std::uint8_t> data) override {
    if (fail_appends) {
      // A failed write may still leave some bytes behind.
      MemStorage::append(path, data.first(data.size() / 2));
      return false;
    }
    return MemStorage::append(path, data);
  }
  bool write_atomic(std::string_view path, std::span<const std::uint8_t> data) override {
    if (fail_saves && path.find("current") == std::string_view::npos) return false;
    return MemStorage::write_atomic(path, data);
  }
};

std::vector<std::string> fit_files(Storage& st) {
  std::vector<std::string> out;
  for (const auto& n : st.list("rides")) {
    if (n.size() > 4 && n.substr(n.size() - 4) == ".fit") out.push_back("rides/" + n);
  }
  return out;
}

int moving_s(const RideEngine& e) { return static_cast<int>(e.snapshot().moving_ms / 1000); }

}  // namespace

TEST_CASE("recorder: a failed save never mixes into the next ride") {
  FlakyStorage st;
  Recorder rec{st, no_clock};
  {
    RideEngine e{UserProfile{}};
    Replay r{load_synthetic()};
    ride(e, rec, r, 900);
    e.stop(900000);
    st.fail_saves = true;
    CHECK_FALSE(rec.finish(e, 900000).has_value());
    CHECK_FALSE(rec.active());
    CHECK(st.exists(Recorder::kCurrentFit));  // kept so the ride can still be recovered
  }
  st.fail_saves = false;
  RideEngine e{UserProfile{}};
  Replay r{load_synthetic()};
  ride(e, rec, r, 500);
  e.stop(500000);
  REQUIRE(rec.finish(e, 500000).has_value());
  CHECK_FALSE(st.exists(Recorder::kCurrentFit));
  const auto files = fit_files(st);
  REQUIRE(files.size() == 2);
  int sessions = 0;
  for (const auto& f : files) {
    const auto bytes = st.read(f);
    REQUIRE(bytes.has_value());
    CHECK(fit_crc(*bytes) == 0);
    const FitScan scan = fit_scan(*bytes);
    CHECK(scan.complete);
    CHECK(scan.sessions == 1);
    CHECK(scan.timer_starts >= 1);
    CHECK(scan.records.size() <= 905);  // never both rides in one file
    sessions += scan.sessions;
  }
  CHECK(sessions == 2);
}

TEST_CASE("recorder: a ride that cannot be recovered is set aside, not deleted") {
  FlakyStorage st;
  Recorder rec{st, no_clock};
  {
    RideEngine e{UserProfile{}};
    Replay r{load_synthetic()};
    ride(e, rec, r, 300);
  }
  // Power cut, then the next ride starts while saves still fail.
  st.power_cut();
  Recorder rec2{st, no_clock};
  st.fail_saves = true;
  RideEngine e{UserProfile{}};
  Replay r{load_synthetic()};
  ride(e, rec2, r, 200);
  CHECK(st.exists("rides/unrecovered-1.fit"));
  st.fail_saves = false;
  e.stop(200000);
  const auto path = rec2.finish(e, 200000);
  REQUIRE(path.has_value());
  const FitScan scan = fit_scan(*st.read(*path));
  CHECK(scan.complete);
  CHECK(scan.records.size() <= 205);
}

TEST_CASE("recorder: failed appends are retried and lose no records") {
  FlakyStorage st;
  Recorder rec{st, no_clock};
  RideEngine e{UserProfile{}};
  Replay r{load_synthetic()};
  e.start(0);
  for (int s = 0; s <= 600; ++s) {
    const Millis t = s * 1000LL;
    st.fail_appends = s >= 100 && s < 140;
    r.advance_to(t, e);
    e.tick(t);
    rec.on_tick(e, t);
  }
  e.stop(600000);
  const auto path = rec.finish(e, 600000);
  REQUIRE(path.has_value());
  const auto bytes = st.read(*path);
  CHECK(fit_crc(*bytes) == 0);
  const FitScan scan = fit_scan(*bytes);
  CHECK(scan.complete);
  const int extra = static_cast<int>(scan.records.size()) - moving_s(e);
  CHECK(extra >= 0);
  CHECK(extra <= 5);
}
