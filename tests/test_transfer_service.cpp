#include <doctest/doctest.h>

#include <string>

#include "core/nav/route_library.hpp"
#include "core/transfer/crc32.hpp"
#include "core/transfer/transfer_service.hpp"
#include "tests/ride_fixtures.hpp"
#include "nav_fixtures.hpp"
#include <fstream>
#include <iterator>
#include "ui/config_checks.hpp"

using namespace hog;
using hog::test::recorded_ride;

namespace {

constexpr std::uint16_t kMtu = 185;

void put_u32(Bytes& b, std::uint32_t v) {
  for (int i = 0; i < 4; ++i) b.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
}

Bytes start(const Bytes& file, std::uint8_t format, const std::string& name) {
  Bytes b{0x01};
  put_u32(b, static_cast<std::uint32_t>(file.size()));
  put_u32(b, crc32(file));
  b.push_back(format);
  b.push_back(static_cast<std::uint8_t>(name.size()));
  b.insert(b.end(), name.begin(), name.end());
  return b;
}

Bytes text(const std::string& s) { return {s.begin(), s.end()}; }

Bytes named(std::uint8_t op, const std::string& name) {
  Bytes b{op, static_cast<std::uint8_t>(name.size())};
  b.insert(b.end(), name.begin(), name.end());
  return b;
}

// Accepts JSON containing "ok"; anything else is an error with a reason.
bool check(std::string_view t, std::string& why) {
  if (t.find("\"ok\"") != std::string_view::npos) return true;
  why = "not ok";
  return false;
}

struct Fixture {
  MemStorage st;
  RouteLibrary lib{st};
  RideIndex idx{st};
  TransferService svc{st, lib, idx, ConfigChecks{check, check, check}};
  Fixture() { st.write_atomic("rides/2024-01-01-000000.fit", recorded_ride()); }

  // Sends a whole file; returns every control notification.
  std::vector<Bytes> send(const Bytes& file, std::uint8_t format, const std::string& name) {
    std::vector<Bytes> notes;
    auto add = [&](const Outgoing& o) { notes.insert(notes.end(), o.control.begin(), o.control.end()); };
    add(svc.on_control(start(file, format, name), kMtu));
    std::uint16_t seq = 0;
    for (std::size_t at = 0; at < file.size(); at += 180, ++seq) {
      Bytes f{static_cast<std::uint8_t>(seq), static_cast<std::uint8_t>(seq >> 8)};
      f.insert(f.end(), file.begin() + static_cast<std::ptrdiff_t>(at),
               file.begin() + static_cast<std::ptrdiff_t>(std::min(at + 180, file.size())));
      add(svc.on_data(f));
    }
    add(svc.on_control(Bytes{0x02}, kMtu));
    return notes;
  }
};

}  // namespace

TEST_CASE("transfer service: opcodes reach the right handler") {
  Fixture f;
  const Outgoing list = f.svc.on_control(Bytes{0x04}, kMtu);
  REQUIRE_FALSE(list.control.empty());
  CHECK(list.control[0][0] == 0x14);
  f.svc.on_disconnect();
  const Outgoing st = f.svc.on_control(start(text("x"), 0, "a.gpx"), kMtu);
  REQUIRE(st.control.size() == 1);
  CHECK(st.control[0][0] == 0x10);  // READY
}

TEST_CASE("transfer service: a second operation while one runs is busy") {
  Fixture f;
  f.svc.on_control(named(0x05, "2024-01-01-000000.fit"), kMtu);
  Outgoing o = f.svc.on_control(start(text("x"), 0, "a.gpx"), kMtu);
  REQUIRE(o.control.size() == 1);
  CHECK(o.control[0][1] == 7);
  f.svc.on_disconnect();
  f.svc.on_control(start(text("x"), 0, "a.gpx"), kMtu);
  o = f.svc.on_control(Bytes{0x04}, kMtu);
  REQUIRE(o.control.size() == 1);
  CHECK(o.control[0][1] == 7);
}

TEST_CASE("transfer service: settings upload saved when valid") {
  Fixture f;
  const auto notes = f.send(text("{\"ok\":1}"), 3, "settings.json");
  REQUIRE_FALSE(notes.empty());
  CHECK(notes.back()[0] == 0x12);
  CHECK(std::string(notes.back().begin() + 2, notes.back().end()) == "settings.json");
  const auto saved = f.st.read("settings.json");
  REQUIRE(saved.has_value());
  CHECK(std::string(saved->begin(), saved->end()) == "{\"ok\":1}");
  CHECK(f.svc.take_received() == std::optional<std::string>("settings.json"));
}

TEST_CASE("transfer service: settings with errors is refused and storage unchanged") {
  Fixture f;
  f.st.write_atomic("settings.json", text("{\"old\":1}"));
  const auto notes = f.send(text("{\"bad\":1}"), 3, "settings.json");
  REQUIRE_FALSE(notes.empty());
  CHECK(notes.back()[0] == 0x13);
  CHECK(notes.back()[1] == 9);
  // The reason the check gave goes to the phone.
  CHECK(std::string(notes.back().begin() + 3, notes.back().end()) == "not ok");
  const auto saved = f.st.read("settings.json");
  CHECK(std::string(saved->begin(), saved->end()) == "{\"old\":1}");
  CHECK_FALSE(f.svc.take_received().has_value());
}

TEST_CASE("transfer service: pages upload saved when valid") {
  Fixture f;
  const auto notes = f.send(text("{\"ok\":2}"), 4, "pages.json");
  CHECK(notes.back()[0] == 0x12);
  CHECK(f.st.exists("pages.json"));
  CHECK(f.svc.take_received() == std::optional<std::string>("pages.json"));
}

TEST_CASE("transfer service: a Ride with GPS sign-in from the phone is saved as rwgps.json") {
  Fixture f;
  const auto notes = f.send(text("{\"ok\":2}"), 5, "rwgps.json");
  CHECK(notes.back()[0] == 0x12);
  CHECK(f.st.exists("rwgps.json"));
  CHECK(f.svc.take_received() == std::optional<std::string>("rwgps.json"));
}

TEST_CASE("transfer service: config over 64 KiB is too large") {
  Fixture f;
  Bytes big(64 * 1024 + 1, ' ');
  const Outgoing o = f.svc.on_control(start(big, 3, "settings.json"), kMtu);
  REQUIRE(o.control.size() == 1);
  CHECK(o.control[0][1] == 1);
}

TEST_CASE("transfer service: unknown format is refused") {
  Fixture f;
  const Outgoing o = f.svc.on_control(start(text("x"), 9, "x"), kMtu);
  REQUIRE(o.control.size() == 1);
  CHECK(o.control[0][0] == 0x13);
}

TEST_CASE("transfer service: disconnect resets both directions") {
  Fixture f;
  f.svc.on_control(named(0x05, "2024-01-01-000000.fit"), kMtu);
  f.svc.on_disconnect();
  CHECK(f.svc.on_control(start(text("x"), 0, "a.gpx"), kMtu).control[0][0] == 0x10);
  f.svc.on_disconnect();
  CHECK_FALSE(f.st.exists("routes/incoming.part"));
  CHECK(f.svc.on_control(Bytes{0x04}, kMtu).control[0][0] == 0x14);
}

TEST_CASE("transfer service: names the rides marked synced") {
  Fixture f;
  f.svc.on_control(named(0x06, "2024-01-01-000000.fit"), kMtu);
  CHECK(f.svc.take_synced() == std::vector<std::string>{"2024-01-01-000000.fit"});
  CHECK(f.svc.take_synced().empty());
}

TEST_CASE("transfer service: device checks use the real settings and pages parsers") {
  const ConfigChecks c = device_config_checks();
  std::string why;
  CHECK(c.settings("{\"version\":1,\"units\":\"metric\"}", why));
  CHECK_FALSE(c.settings("{\"version\":1,\"units\":\"furlongs\"}", why));
  CHECK(why == "units: expected \"metric\" or \"imperial\", using metric");
  // Keys the device does not know are ignored, as at start-up, so a file read from the device
  // with a key from a newer version (or the rider's own) can be sent back.
  CHECK(c.settings("{\"version\":1,\"units\":\"metric\",\"foo\":1}", why));
  why.clear();
  CHECK_FALSE(c.settings("{\"version\":1,\"foo\":1,\"hr_zones_pct\":[90,80,70,60]}", why));
  CHECK(why.rfind("hr_zones_pct:", 0) == 0);
  // No text at all would reset every setting.
  CHECK_FALSE(c.settings("", why));
  CHECK_FALSE(c.settings(" \n\t ", why));
  CHECK(why == "the file is empty");
  why.clear();
  CHECK(c.pages("{\"version\":1,\"pages\":[{\"name\":\"A\",\"layout\":\"full\",\"fields\":[\"speed\"]}]}", why));
  CHECK_FALSE(c.pages("{\"version\":1,\"pages\":[{\"name\":\"A\",\"layout\":\"full\",\"fields\":[\"nope\"]}]}", why));
  CHECK_FALSE(why.empty());
  CHECK_FALSE(c.pages("not json", why));
}

namespace {

std::optional<std::vector<std::pair<int, Bytes>>> golden_frames(const std::string& file) {
  std::ifstream in(std::string(HOG_BUILD_DIR) + "/route_frames/" + file, std::ios::binary);
  if (!in) return std::nullopt;
  const Bytes all{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
  std::vector<std::pair<int, Bytes>> out;
  for (std::size_t i = 0; i + 3 <= all.size();) {
    const std::size_t len = all[i + 1] | all[i + 2] << 8;
    out.emplace_back(all[i], Bytes(all.begin() + static_cast<std::ptrdiff_t>(i + 3),
                                   all.begin() + static_cast<std::ptrdiff_t>(i + 3 + len)));
    i += 3 + len;
  }
  return out;
}

bool have_golden(const std::optional<std::vector<std::pair<int, Bytes>>>& f, const char* name) {
  if (f) return true;
#ifdef HOG_HAVE_NODE
  const std::string why = std::string("golden frames missing (ctest makes them first): ") + name;
  FAIL_CHECK(why);
#else
  const std::string why = std::string("golden frames skipped, node not installed: ") + name;
  MESSAGE(why);
#endif
  return false;
}

}  // namespace

TEST_CASE("transfer service: golden sync frames from the phone page") {
  const auto frames = golden_frames("sync.frames");
  if (!have_golden(frames, "sync.frames")) return;
  REQUIRE(frames->size() == 4);  // LIST, GET, ACK_IN 4096, MARK_SYNCED
  Fixture f;
  std::vector<Outgoing> got;
  for (const auto& [ch, fr] : *frames) {
    REQUIRE(ch == 0);
    got.push_back(f.svc.on_control(fr, 247));
    if (got.size() == 1) {
      while (!got.back().control.empty() && got.back().control.back()[0] != 0x15) {
        got.back() = f.svc.pump();
      }
    }
    // A capped number of frames per call: pump the rest of the window as the radio code would.
    for (Outgoing more = f.svc.pump(); !more.out.empty(); more = f.svc.pump()) {
      got.back().out.insert(got.back().out.end(), more.out.begin(), more.out.end());
    }
  }
  CHECK(got[1].control.at(0)[0] == 0x14);
  CHECK(got[1].control.at(0)[9] == 1);  // kind: FIT
  std::size_t first = 0;
  for (const auto& o : got[1].out) first += o.size() - 2;
  CHECK(first == 4096);
  CHECK_FALSE(got[2].out.empty());  // ACK_IN 4096 opens the window again
  f.svc.on_disconnect();
  const Outgoing mark = f.svc.on_control(frames->at(3).second, 247);
  REQUIRE(mark.control.size() == 1);
  CHECK(mark.control[0][0] == 0x12);
  CHECK(f.idx.unsynced() == 0);
}

TEST_CASE("transfer service: golden settings upload from the phone page") {
  const auto frames = golden_frames("settings.frames");
  if (!have_golden(frames, "settings.frames")) return;
  MemStorage st;
  RouteLibrary lib{st};
  RideIndex idx{st};
  TransferService svc{st, lib, idx, device_config_checks()};
  Outgoing last;
  for (const auto& [ch, fr] : *frames) last = ch == 0 ? svc.on_control(fr, 185) : svc.on_data(fr);
  REQUIRE_FALSE(last.control.empty());
  CHECK(last.control.back()[0] == 0x12);
  const auto saved = st.read("settings.json");
  REQUIRE(saved.has_value());
  CHECK(*saved == navfix::read("phone_settings.json"));
}

TEST_CASE("transfer service: read settings is refused while a route comes in") {
  Fixture f;
  f.svc.on_control(start(Bytes(10, 0x20), 0, "r"), kMtu);
  const Outgoing o = f.svc.on_control(Bytes{0x08}, kMtu);
  REQUIRE(o.control.size() == 1);
  CHECK(o.control[0][0] == 0x13);
  CHECK(o.control[0][1] == 7);
  const Outgoing after = f.svc.on_control(Bytes{0x03}, kMtu);
  (void)after;
  const Outgoing read = f.svc.on_control(Bytes{0x08}, kMtu);
  REQUIRE_FALSE(read.control.empty());
  CHECK(read.control[0][0] == 0x14);
  CHECK(read.control[0][9] == 2);
}

TEST_CASE("transfer service: a refused settings file says why, cut to fit the MTU") {
  MemStorage st;
  RouteLibrary lib{st};
  RideIndex idx{st};
  TransferService svc{st, lib, idx, device_config_checks()};
  const Bytes file = text("{\"version\":1,\"power_zones_pct\":[1,2]}");
  for (const std::uint16_t mtu : {std::uint16_t{247}, std::uint16_t{23}}) {
    CAPTURE(mtu);
    std::vector<Bytes> notes;
    auto add = [&](const Outgoing& o) { notes.insert(notes.end(), o.control.begin(), o.control.end()); };
    add(svc.on_control(start(file, 3, "settings.json"), mtu));
    Bytes data{0, 0};
    data.insert(data.end(), file.begin(), file.end());
    add(svc.on_data(data));
    add(svc.on_control(Bytes{0x02}, mtu));
    REQUIRE_FALSE(notes.empty());
    const Bytes& err = notes.back();
    REQUIRE(err[0] == 0x13);
    CHECK(err[1] == 9);
    CHECK(err.size() == 3u + err[2]);
    CHECK(err.size() <= mtu - 3u);
    const std::string msg(err.begin() + 3, err.end());
    CHECK(std::string("power_zones_pct: expected 6 rising numbers").rfind(msg.substr(0, 20), 0) == 0);
  }
  CHECK_FALSE(st.exists("settings.json"));
}

TEST_CASE("transfer service: a transfer the phone stops moving times out") {
  Fixture f;
  CHECK(f.svc.tick(1000).control.empty());
  f.svc.on_control(named(0x05, "2024-01-01-000000.fit"), kMtu);  // GET, never acknowledged
  CHECK(f.svc.tick(2000).control.empty());
  CHECK(f.svc.tick(2000 + TransferService::kStallMs - 1).control.empty());
  const Outgoing o = f.svc.tick(2000 + TransferService::kStallMs);
  REQUIRE(o.control.size() == 1);
  CHECK(o.control[0][0] == 0x13);
  CHECK(o.control[0][1] == 8);
  CHECK(std::string(o.control[0].begin() + 3, o.control[0].end()) == "timed out");
  // Free for the next request.
  const Outgoing list = f.svc.on_control(Bytes{0x04}, kMtu);
  REQUIRE_FALSE(list.control.empty());
  CHECK(list.control[0][0] == 0x14);

  // A route that stops coming in times out too; one that keeps moving does not.
  Fixture g;
  g.svc.on_control(start(Bytes(10000, 0x20), 0, "r"), kMtu);
  g.svc.tick(0);
  for (std::uint32_t t = 10000; t <= 100000; t += 10000) {
    g.svc.on_data(Bytes{static_cast<std::uint8_t>(t / 10000 - 1), 0, 0x20});
    CHECK(g.svc.tick(t).control.empty());
  }
  CHECK(g.svc.tick(100000 + TransferService::kStallMs).control.size() == 1);
  CHECK_FALSE(g.st.exists("routes/incoming.part"));
}

TEST_CASE("transfer service: frames still going out keep a slow GET alive") {
  Fixture f;
  f.svc.tick(0);
  // GET sends the first frames at once; the phone has not written anything since.
  REQUIRE_FALSE(f.svc.on_control(named(0x05, "2024-01-01-000000.fit"), kMtu).out.empty());
  std::uint32_t t = 0;
  // The radio takes a few frames every 20 s: each one counts as the transfer moving.
  for (;;) {
    t += 20000;
    const Outgoing more = f.svc.pump();
    CHECK(f.svc.tick(t).control.empty());
    if (more.out.empty()) break;  // the window is full: the phone has to acknowledge now
  }
  CHECK(t > 20000);
  // Nothing moving at all: dropped once the stall time has passed since the last frame.
  const Outgoing o = f.svc.tick(t + TransferService::kStallMs);
  REQUIRE(o.control.size() == 1);
  CHECK(o.control[0][1] == 8);
}
