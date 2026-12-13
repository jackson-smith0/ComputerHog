#include <doctest/doctest.h>

#include <string>

#include "core/record/fit_scan.hpp"
#include "core/transfer/crc32.hpp"
#include "core/transfer/ride_index.hpp"
#include "tests/alloc_counter.hpp"
#include "tests/ride_fixtures.hpp"

using namespace hog;
using hog::test::CountingStorage;
using hog::test::recorded_ride;

namespace {

void put(MemStorage& st, const std::string& path, const std::vector<std::uint8_t>& b) {
  REQUIRE(st.write_atomic(path, b));
}

}  // namespace

TEST_CASE("ride index: built from rides on storage") {
  MemStorage st;
  const auto& ride = recorded_ride();
  REQUIRE(ride.size() > 1000);
  put(st, "rides/2024-01-01-000000.fit", ride);
  put(st, "rides/2024-01-02-080000.fit", ride);
  RideIndex idx(st);
  const auto& rides = idx.refresh();
  REQUIRE(rides.size() == 2);
  const FitScan scan = fit_scan(ride);
  for (const auto& r : rides) {
    CHECK(r.size == ride.size());
    CHECK(r.crc == crc32(ride));
    CHECK(r.distance_m == doctest::Approx(scan.session_distance_m));
    CHECK(r.start_utc == *scan.first_timer_start_unix_s);
    CHECK(r.moving_s > 1500);
    CHECK(r.moving_s <= 1800);
    CHECK_FALSE(r.synced);
  }
  CHECK(rides[0].name == "2024-01-02-080000.fit");  // newest first
  CHECK(idx.unsynced() == 2);
  CHECK(st.exists(RideIndex::kPath));
}

TEST_CASE("ride index: skips ride in progress") {
  MemStorage st;
  put(st, "rides/2024-01-01-000000.fit", recorded_ride());
  put(st, "rides/current.fit", recorded_ride());
  put(st, "rides/current.state", {1, 2, 3});
  RideIndex idx(st);
  const auto& rides = idx.refresh();
  REQUIRE(rides.size() == 1);
  CHECK(rides[0].name == "2024-01-01-000000.fit");
  CHECK(idx.to_json().find("current") == std::string::npos);
}

TEST_CASE("ride index: drops deleted rides") {
  MemStorage st;
  put(st, "rides/a.fit", recorded_ride());
  put(st, "rides/b.fit", recorded_ride());
  {
    RideIndex idx(st);
    CHECK(idx.refresh().size() == 2);
  }
  st.remove("rides/a.fit");
  RideIndex idx(st);
  const auto& rides = idx.refresh();
  REQUIRE(rides.size() == 1);
  CHECK(rides[0].name == "b.fit");
}

TEST_CASE("ride index: corrupt index is rebuilt") {
  MemStorage st;
  put(st, "rides/a.fit", recorded_ride());
  const std::string junk = "{\"version\":1,\"rides\":[{\"name\":";
  put(st, RideIndex::kPath, {junk.begin(), junk.end()});
  RideIndex idx(st);
  CHECK(idx.refresh().size() == 1);
  CHECK(idx.unsynced() == 1);
}

TEST_CASE("ride index: mark synced survives reload") {
  MemStorage st;
  put(st, "rides/a.fit", recorded_ride());
  put(st, "rides/b.fit", recorded_ride());
  {
    RideIndex idx(st);
    idx.refresh();
    CHECK(idx.mark_synced("a.fit"));
    CHECK_FALSE(idx.mark_synced("zzz.fit"));
    CHECK(idx.unsynced() == 1);
  }
  RideIndex idx(st);
  const auto& rides = idx.refresh();
  REQUIRE(rides.size() == 2);
  for (const auto& r : rides) CHECK(r.synced == (r.name == "a.fit"));
}

TEST_CASE("ride index: refresh does not rescan indexed rides") {
  CountingStorage st;
  put(st, "rides/a.fit", recorded_ride());
  {
    RideIndex idx(st);
    idx.refresh();
  }
  CHECK(st.fit_read_ats > 0);
  st.fit_read_ats = 0;
  RideIndex idx(st);
  idx.refresh();
  idx.refresh();
  CHECK(st.fit_read_ats == 0);
}

TEST_CASE("ride index: describing a 3 MB ride stays small") {
  MemStorage st;
  // A ride with 3 MB of padding after its header: only the tail is parsed, all of it is CRCd.
  std::vector<std::uint8_t> big(recorded_ride().begin(), recorded_ride().begin() + 14);
  big.resize(14 + 3 * 1024 * 1024, 0);
  big.insert(big.end(), recorded_ride().begin() + 14, recorded_ride().end());
  put(st, "rides/big.fit", big);
  alloc::reset_peak();
  const std::size_t before = alloc::live();
  const auto e = describe_ride(st, "rides/big.fit");
  REQUIRE(e.has_value());
  CHECK(alloc::peak() - before < 16 * 1024);
  CHECK(e->size == big.size());
  CHECK(e->crc == crc32(big));
  CHECK(e->distance_m == doctest::Approx(fit_scan(recorded_ride()).session_distance_m));
}

namespace {

// Storage whose read_at on ride files can be made to fail, once or always, and whose size()
// can be made to fail.
class FlakyStorage : public MemStorage {
 public:
  std::optional<std::vector<std::uint8_t>> read_at(std::string_view p, std::size_t o,
                                                   std::size_t n) override {
    if (p.ends_with(".fit") && fail_read_at > 0 && --fail_read_at == 0) return std::nullopt;
    return MemStorage::read_at(p, o, n);
  }
  std::optional<std::size_t> size(std::string_view p) override {
    if (fail_size) return std::nullopt;
    return MemStorage::size(p);
  }
  int fail_read_at = 0;  // the Nth read_at of a ride file fails
  bool fail_size = false;
};

std::string index_with(const std::string& entry) {
  return "{\"version\":1,\"rides\":[\n" + entry + "\n]}\n";
}

}  // namespace

TEST_CASE("ride index: a failed read is not remembered, and the next refresh gets it right") {
  FlakyStorage st;
  put(st, "rides/a.fit", recorded_ride());
  {
    RideIndex idx(st);
    st.fail_read_at = 2;  // the second chunk
    CHECK(idx.refresh().empty());
    CHECK(idx.pending() == 0);
  }
  RideIndex idx(st);  // reloads what was saved
  const auto& rides = idx.refresh();
  REQUIRE(rides.size() == 1);
  CHECK(rides[0].crc == crc32(recorded_ride()));
  CHECK(rides[0].size == recorded_ride().size());
  RideIndex again(st);
  REQUIRE(again.refresh().size() == 1);
  CHECK(again.rides()[0].crc == crc32(recorded_ride()));
}

TEST_CASE("ride index: a ride whose size cannot be read is not listed") {
  FlakyStorage st;
  put(st, "rides/a.fit", recorded_ride());
  st.fail_size = true;
  CHECK_FALSE(describe_ride(st, "rides/a.fit").has_value());
  RideIndex idx(st);
  CHECK(idx.refresh().empty());
  st.fail_size = false;
  REQUIRE(idx.refresh().size() == 1);
  CHECK(idx.rides()[0].size == recorded_ride().size());
}

TEST_CASE("ride index: an unsynced ride whose size changed is described again") {
  MemStorage st;
  put(st, "rides/a.fit", recorded_ride());
  put(st, "rides/b.fit", recorded_ride());
  {
    RideIndex idx(st);
    idx.refresh();
    idx.mark_synced("b.fit");
  }
  std::vector<std::uint8_t> other(recorded_ride().begin(), recorded_ride().end() - 100);
  put(st, "rides/a.fit", other);
  put(st, "rides/b.fit", other);
  RideIndex idx(st);
  idx.refresh();
  for (const auto& r : idx.rides()) {
    // a is read again; b is on Strava already and is left as it was.
    CHECK(r.size == (r.name == "a.fit" ? other.size() : recorded_ride().size()));
    CHECK(r.crc == (r.name == "a.fit" ? crc32(other) : crc32(recorded_ride())));
  }
}

TEST_CASE("ride index: out of range values in index.json are not trusted") {
  const std::string good =
      R"({"name":"a.fit","size":10,"crc":5,"start":1700000000,"distance_m":1.5,"moving_s":60,"synced":true})";
  for (const std::string bad : {
           R"({"name":"a.fit","size":-5,"crc":5,"start":1700000000,"distance_m":1.5,"moving_s":60,"synced":true})",
           R"({"name":"a.fit","size":10,"crc":1e20,"start":1700000000,"distance_m":1.5,"moving_s":60,"synced":true})",
           R"({"name":"a.fit","size":10.5,"crc":5,"start":1700000000,"distance_m":1.5,"moving_s":60,"synced":true})",
           R"({"name":"a.fit","size":10,"crc":5,"start":"soon","distance_m":1.5,"moving_s":60,"synced":true})",
           R"({"name":"a.fit","size":10,"crc":5,"start":1700000000,"distance_m":-1,"moving_s":60,"synced":true})",
           R"({"name":"a.fit","size":10,"crc":5,"start":1700000000,"distance_m":1.5,"moving_s":-60,"synced":true})",
           R"({"name":"a.fit","size":10,"crc":5,"start":1700000000,"distance_m":1.5,"moving_s":60})",
       }) {
    CAPTURE(bad);
    MemStorage st;
    put(st, "rides/a.fit", std::vector<std::uint8_t>(10, 0));
    put(st, RideIndex::kPath, [&] { const auto t = index_with(bad); return std::vector<std::uint8_t>(t.begin(), t.end()); }());
    RideIndex idx(st);
    REQUIRE(idx.refresh().size() == 1);
    // Described again from the file: not synced, and the real CRC.
    CHECK_FALSE(idx.rides()[0].synced);
    CHECK(idx.rides()[0].crc == crc32(std::vector<std::uint8_t>(10, 0)));
  }
  MemStorage st;
  put(st, "rides/a.fit", std::vector<std::uint8_t>(10, 0));
  put(st, RideIndex::kPath, [&] { const auto t = index_with(good); return std::vector<std::uint8_t>(t.begin(), t.end()); }());
  RideIndex idx(st);
  REQUIRE(idx.refresh().size() == 1);
  CHECK(idx.rides()[0].synced);
  CHECK(idx.rides()[0].crc == 5);
}

TEST_CASE("ride index: only plain ride names are listed") {
  CHECK(is_ride_file_name("2026-12-11-073000.fit"));
  CHECK(is_ride_file_name("2026-12-11-073000-2.fit"));
  CHECK_FALSE(is_ride_file_name("current.fit"));
  CHECK_FALSE(is_ride_file_name("unrecovered-1.fit"));
  CHECK_FALSE(is_ride_file_name(".hidden.fit"));
  CHECK_FALSE(is_ride_file_name("a\\b.fit"));
  CHECK_FALSE(is_ride_file_name("a\"b.fit"));
  CHECK_FALSE(is_ride_file_name("a/b.fit"));
  CHECK_FALSE(is_ride_file_name(std::string(61, 'x') + ".fit"));
  CHECK(is_ride_file_name(std::string(60, 'x') + ".fit"));
  CHECK_FALSE(is_ride_file_name("caf\xc3\xa9.fit"));
  CHECK_FALSE(is_ride_file_name("index.json"));

  MemStorage st;
  put(st, "rides/2024-01-01-000000.fit", recorded_ride());
  put(st, "rides/unrecovered-1.fit", recorded_ride());
  put(st, "rides/.x.fit", recorded_ride());
  RideIndex idx(st);
  REQUIRE(idx.refresh().size() == 1);
  CHECK(idx.rides()[0].name == "2024-01-01-000000.fit");
}

TEST_CASE("ride index: a big backlog is described a budget at a time") {
  CountingStorage st;
  // 1.5 MiB rides: the budget allows the first one, the rest wait for later refreshes.
  std::vector<std::uint8_t> big(recorded_ride().begin(), recorded_ride().begin() + 14);
  big.resize(14 + 1536 * 1024, 0);
  big.insert(big.end(), recorded_ride().begin() + 14, recorded_ride().end());
  for (int i = 0; i < 3; ++i) put(st, "rides/r" + std::to_string(i) + ".fit", big);
  RideIndex idx(st);
  CHECK(idx.refresh().size() == 1);
  CHECK(idx.pending() == 2);
  CHECK(idx.to_json().find("\"pending\":2") != std::string::npos);
  CHECK(idx.refresh().size() == 2);
  CHECK(idx.pending() == 1);
  CHECK(idx.refresh().size() == 3);
  CHECK(idx.pending() == 0);
  st.fit_read_ats = 0;
  idx.refresh();
  CHECK(st.fit_read_ats == 0);
}

TEST_CASE("ride index: a ride added from memory is not read back") {
  CountingStorage st;
  put(st, "rides/a.fit", recorded_ride());
  const RideEntry e = describe_ride_bytes("rides/a.fit", recorded_ride());
  const auto from_file = describe_ride(st, "rides/a.fit");
  REQUIRE(from_file.has_value());
  CHECK(e.name == "a.fit");
  CHECK(e.size == from_file->size);
  CHECK(e.crc == from_file->crc);
  CHECK(e.start_utc == from_file->start_utc);
  CHECK(e.distance_m == from_file->distance_m);
  CHECK(e.moving_s == from_file->moving_s);
  {
    RideIndex idx(st);
    idx.add(e);
  }
  st.fit_read_ats = 0;
  RideIndex idx(st);
  REQUIRE(idx.refresh().size() == 1);
  CHECK(st.fit_read_ats == 0);
  CHECK(idx.rides()[0].crc == crc32(recorded_ride()));
}

TEST_CASE("ride index: LIST is bounded and puts rides not on Strava first") {
  MemStorage st;
  RideIndex idx(st);
  for (int i = 0; i < 150; ++i) {
    RideEntry e;
    e.name = "ride-" + std::to_string(1000 + i) + ".fit";
    e.start_utc = 1700000000 + i;
    e.synced = i >= 30;  // the 30 oldest are waiting
    idx.add(e);
  }
  const std::string json = idx.to_json();
  CHECK(json.size() < 16 * 1024);
  CHECK(json.find("\"more\":50") != std::string::npos);
  CHECK(json.find("\"unlisted\":0") != std::string::npos);
  for (int i = 0; i < 30; ++i) CHECK(json.find("ride-" + std::to_string(1000 + i) + ".fit") != std::string::npos);
  CHECK(json.find("ride-1149.fit") != std::string::npos);   // newest synced
  CHECK(json.find("ride-1079.fit") == std::string::npos);   // older synced, left out
  CHECK(json.find("ride-1080.fit") != std::string::npos);
}

TEST_CASE("ride index: rides not on Strava past the LIST limit are counted apart") {
  MemStorage st;
  RideIndex idx(st);
  for (int i = 0; i < 140; ++i) {
    RideEntry e;
    e.name = "ride-" + std::to_string(1000 + i) + ".fit";
    e.start_utc = 1700000000 + i;
    e.synced = i >= 130;  // 130 waiting, 10 on Strava
    idx.add(e);
  }
  const std::string json = idx.to_json();
  // 100 listed, all waiting: 30 waiting rides and the 10 synced ones are left out.
  CHECK(json.find("\"more\":10,") != std::string::npos);
  CHECK(json.find("\"unlisted\":30,") != std::string::npos);
  CHECK(json.find("ride-1139.fit") == std::string::npos);
  CHECK(json.find("ride-1129.fit") != std::string::npos);
  // Once the listed ones are on Strava, the rest are listed.
  for (int i = 30; i < 130; ++i) idx.mark_synced("ride-" + std::to_string(1000 + i) + ".fit");
  const std::string next = idx.to_json();
  CHECK(next.find("\"unlisted\":0,") != std::string::npos);
  CHECK(next.find("ride-1000.fit") != std::string::npos);
}

namespace {

// Storage where one ride file reads fine up to an offset and fails after it, like a bad sector.
class BadSectorStorage : public hog::test::CountingStorage {
 public:
  std::optional<std::vector<std::uint8_t>> read_at(std::string_view p, std::size_t o,
                                                   std::size_t n) override {
    if (p == bad_path && o + n > bad_from) {
      ++bad_reads;
      return std::nullopt;
    }
    return CountingStorage::read_at(p, o, n);
  }
  std::string bad_path;
  std::size_t bad_from = 0;
  int bad_reads = 0;
};

std::vector<std::uint8_t> padded_ride(std::size_t pad) {
  std::vector<std::uint8_t> big(recorded_ride().begin(), recorded_ride().begin() + 14);
  big.resize(14 + pad, 0);
  big.insert(big.end(), recorded_ride().begin() + 14, recorded_ride().end());
  return big;
}

}  // namespace

TEST_CASE("ride index: a big ride that cannot be read does not hold up the others") {
  BadSectorStorage st;
  // Sorts first, is over the budget alone, and fails past 1000 KB.
  put(st, "rides/a-bad.fit", padded_ride(1100 * 1024));
  st.bad_path = "rides/a-bad.fit";
  st.bad_from = 1000 * 1024;
  for (const char* n : {"b.fit", "c.fit", "d.fit"}) put(st, std::string("rides/") + n, recorded_ride());
  RideIndex idx(st);
  idx.refresh();
  CHECK(st.bad_reads == 1);
  // The bad ride used this refresh's budget, so the rest are read by the next one.
  CHECK(idx.pending() == 3);
  CHECK(idx.refresh().size() == 3);
  CHECK(idx.pending() == 0);
  CHECK(idx.unreadable() == 1);
  // Not read again while its file stays the same.
  st.fit_read_ats = 0;
  idx.refresh();
  CHECK(st.bad_reads == 1);
  CHECK(st.fit_read_ats == 0);
  // GET does not read it either.
  CHECK_FALSE(idx.current("a-bad.fit").has_value());
  CHECK(st.bad_reads == 1);
  // A new copy of the file (another size) is tried again.
  put(st, "rides/a-bad.fit", recorded_ride());
  idx.refresh();
  CHECK(idx.rides().size() == 4);
  CHECK(idx.unreadable() == 0);
}

TEST_CASE("ride index: a ride that changed size past the budget is not listed with its old size") {
  MemStorage st;
  put(st, "rides/a.fit", padded_ride(1536 * 1024));
  put(st, "rides/b.fit", recorded_ride());
  {
    RideIndex idx(st);
    REQUIRE(idx.refresh().size() == 1);  // a only: b waits for the next refresh
    REQUIRE(idx.refresh().size() == 2);
  }
  // Both change; a uses the budget, so b's new size is not read yet.
  put(st, "rides/a.fit", padded_ride(1600 * 1024));
  std::vector<std::uint8_t> b2(recorded_ride().begin(), recorded_ride().end() - 100);
  put(st, "rides/b.fit", b2);
  RideIndex idx(st);
  const auto& rides = idx.refresh();
  REQUIRE(rides.size() == 1);
  CHECK(rides[0].name == "a.fit");
  CHECK(idx.pending() == 1);
  CHECK(idx.to_json().find("b.fit") == std::string::npos);
  // GET reads that one ride and sends its new size and CRC.
  const auto b = idx.current("b.fit");
  REQUIRE(b.has_value());
  CHECK(b->size == b2.size());
  CHECK(b->crc == crc32(b2));
}

TEST_CASE("ride index: the one-line index.json of the earlier format still loads") {
  MemStorage st;
  put(st, "rides/a.fit", std::vector<std::uint8_t>(10, 0));
  put(st, "rides/b.fit", std::vector<std::uint8_t>(20, 0));
  const std::string old =
      R"({"version":1,"rides":[{"name":"a.fit","size":10,"crc":5,"start":1700000000,"distance_m":1.5,"moving_s":60,"synced":true},)"
      R"({"name":"b.fit","size":20,"crc":6,"start":1700000100,"distance_m":2.5,"moving_s":70,"synced":false}]})";
  put(st, RideIndex::kPath, std::vector<std::uint8_t>(old.begin(), old.end()));
  RideIndex idx(st);
  REQUIRE(idx.refresh().size() == 2);
  CHECK(idx.rides()[0].name == "b.fit");
  CHECK_FALSE(idx.rides()[0].synced);
  CHECK(idx.rides()[1].synced);
  CHECK(idx.rides()[1].crc == 5);  // taken from the file, not described again
}

TEST_CASE("ride index: braces and quotes inside names do not confuse the loader") {
  MemStorage st;
  put(st, "rides/a{b}.fit", std::vector<std::uint8_t>(10, 0));
  {
    RideIndex idx(st);
    REQUIRE(idx.refresh().size() == 1);
    idx.mark_synced("a{b}.fit");
  }
  RideIndex idx(st);
  REQUIRE(idx.refresh().size() == 1);
  CHECK(idx.rides()[0].synced);
}

TEST_CASE("ride index: 2000 rides load, refresh and list without a big memory peak") {
  MemStorage st;
  std::string text = "{\"version\":1,\"rides\":[\n";
  for (int i = 0; i < 2000; ++i) {
    const std::string name = "2024-01-01-" + std::to_string(100000 + i) + ".fit";
    put(st, "rides/" + name, std::vector<std::uint8_t>(10, 0));
    text += R"({"name":")" + name +
            R"(","size":10,"crc":1,"start":1700000000,"distance_m":42195.5,"moving_s":5400,"synced":true})";
    text += i + 1 < 2000 ? ",\n" : "\n";
  }
  text += "]}\n";
  put(st, RideIndex::kPath, {text.begin(), text.end()});
  alloc::reset_peak();
  const std::size_t before = alloc::live();
  std::size_t list_size = 0;
  {
    RideIndex idx(st);
    CHECK(idx.refresh().size() == 2000);
    list_size = idx.to_json().size();
    CHECK(idx.mark_synced("2024-01-01-100000.fit"));
  }
  const std::size_t peak = alloc::peak() - before;
  MESSAGE("2000 rides: peak " << peak / 1024 << " KB, LIST " << list_size / 1024 << " KB");
  CHECK(list_size < 16 * 1024);
  CHECK(peak < 450 * 1024);  // mostly the list of rides and the folder listing
}
