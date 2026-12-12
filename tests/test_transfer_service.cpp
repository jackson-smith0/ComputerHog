#include <doctest/doctest.h>

#include <string>

#include "core/nav/route_library.hpp"
#include "core/transfer/crc32.hpp"
#include "core/transfer/transfer_service.hpp"
#include "tests/ride_fixtures.hpp"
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
  TransferService svc{st, lib, idx, ConfigChecks{check, check}};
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

TEST_CASE("transfer service: counts rides marked synced") {
  Fixture f;
  f.svc.on_control(named(0x06, "2024-01-01-000000.fit"), kMtu);
  CHECK(f.svc.take_synced() == 1);
  CHECK(f.svc.take_synced() == 0);
}

TEST_CASE("transfer service: device checks use the real settings and pages parsers") {
  const ConfigChecks c = device_config_checks();
  std::string why;
  CHECK(c.settings("{\"version\":1,\"units\":\"metric\"}", why));
  CHECK_FALSE(c.settings("{\"version\":1,\"units\":\"furlongs\"}", why));
  CHECK_FALSE(why.empty());
  why.clear();
  CHECK(c.pages("{\"version\":1,\"pages\":[{\"name\":\"A\",\"layout\":\"full\",\"fields\":[\"speed\"]}]}", why));
  CHECK_FALSE(c.pages("{\"version\":1,\"pages\":[{\"name\":\"A\",\"layout\":\"full\",\"fields\":[\"nope\"]}]}", why));
  CHECK_FALSE(why.empty());
  CHECK_FALSE(c.pages("not json", why));
}
