#include <doctest/doctest.h>

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "core/power/power_log.hpp"
#include "hal/mem_storage.hpp"

using namespace hog;

namespace {

std::string text(MemStorage& st, const std::string& path) {
  const auto b = st.read(path);
  REQUIRE(b.has_value());
  return std::string(b->begin(), b->end());
}

int count_lines(const std::string& s) {
  int n = 0;
  for (const char c : s) n += c == '\n';
  return n;
}

}  // namespace

TEST_CASE("power log: a line has every header column, blanks for unknowns") {
  BatterySample s;
  s.uptime_ms = 125'400;
  s.utc_s = 1'797'000'000;
  s.battery_mv = 3987;
  s.battery_pct = 82;
  s.charge_status = 3;
  s.ride = "running";
  s.brightness_pct = 60;
  s.cpu_max_mhz = 240;
  s.cpu_min_mhz = 80;
  s.gnss_fix = true;
  s.sats = 11;
  s.ble_links = 2;
  s.map_redraws = 4;
  s.map_busy_ms = 830;
  s.free_internal_kb = 90;
  s.min_free_internal_kb = 70;
  s.free_psram_kb = 6000;
  CHECK(power_csv_line(s) ==
        "125,1797000000,3987,82,3,0,running,1,60,240,80,1,11,0,2,4,830,90,70,6000\n");

  const BatterySample blank;
  const std::string line = power_csv_line(blank);
  CHECK(line == "0,,,,,0,idle,1,0,0,0,0,0,0,0,0,0,0,0,0\n");
  auto commas = [](const std::string& l) { return std::count(l.begin(), l.end(), ','); };
  CHECK(commas(line) == commas(power_csv_header()));
}

TEST_CASE("power log: names") {
  CHECK(power_log_number("power-0001.csv") == 1);
  CHECK(power_log_number("power-12345.csv") == 12345);
  CHECK_FALSE(power_log_number("power-.csv").has_value());
  CHECK_FALSE(power_log_number("power-12a.csv").has_value());
  CHECK_FALSE(power_log_number("power-0001.txt").has_value());
  CHECK_FALSE(power_log_number("notes.csv").has_value());
}

TEST_CASE("power log: one file per start, numbered on, a line a minute") {
  MemStorage st;
  {
    PowerLog log(st);
    REQUIRE(log.start());
    CHECK(log.path() == "power/power-0001.csv");
    BatterySample s;
    s.uptime_ms = 1000;
    CHECK(log.maybe_add(s));  // the first sample at once
    s.uptime_ms = 30'000;
    CHECK_FALSE(log.maybe_add(s));
    CHECK(log.maybe_add(s, true));  // forced (charger plugged in)
    s.uptime_ms = 89'999;
    CHECK_FALSE(log.maybe_add(s));
    s.uptime_ms = 90'000;
    CHECK(log.maybe_add(s));
    CHECK(log.lines() == 3);
    const std::string t = text(st, log.path());
    CHECK(t.starts_with(power_csv_header()));
    CHECK(count_lines(t) == 4);
  }
  PowerLog second(st);
  REQUIRE(second.start());
  CHECK(second.path() == "power/power-0002.csv");
  CHECK(st.exists("power/power-0001.csv"));
}

TEST_CASE("power log: keeps only the newest files, other files left alone") {
  MemStorage st;
  const std::string header = power_csv_header();
  const std::vector<std::uint8_t> b(header.begin(), header.end());
  for (int i = 3; i < 3 + static_cast<int>(PowerLog::kKeep) + 5; ++i) {
    char name[40];
    std::snprintf(name, sizeof name, "power/power-%04d.csv", i);
    REQUIRE(st.write_atomic(name, b));
  }
  REQUIRE(st.write_atomic("power/fixed-240mhz", {}));
  PowerLog log(st);
  REQUIRE(log.start());
  CHECK(log.path() == "power/power-0048.csv");
  int logs = 0;
  for (const std::string& n : st.list("power")) logs += power_log_number(n).has_value();
  CHECK(logs == static_cast<int>(PowerLog::kKeep));
  CHECK_FALSE(st.exists("power/power-0008.csv"));
  CHECK(st.exists("power/power-0009.csv"));
  CHECK(st.exists("power/fixed-240mhz"));
}

TEST_CASE("power log: nothing written before start") {
  MemStorage st;
  PowerLog log(st);
  CHECK_FALSE(log.maybe_add(BatterySample{}));
  CHECK(st.list("power").empty());
}
