#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>

#include "core/ride/elevation.hpp"

using namespace hog;

namespace {
GnssFix alt_fix(Millis t, float alt, float hdop = 0.9f) {
  GnssFix f{};
  f.t = t;
  f.valid = true;
  f.alt_m = alt;
  f.hdop = hdop;
  f.sats = 12;
  return f;
}
}  // namespace

TEST_CASE("pressure to altitude") {
  CHECK(ElevationTracker::pressure_to_altitude_m(101325.f, 101325.f) == doctest::Approx(0.f));
  CHECK(ElevationTracker::pressure_to_altitude_m(89874.6f, 101325.f) ==
        doctest::Approx(1000.f).epsilon(0.002));
}

TEST_CASE("no data gives no altitude") {
  ElevationTracker e;
  CHECK_FALSE(e.altitude_m().has_value());
  CHECK_FALSE(e.grade_pct().has_value());
}

TEST_CASE("ascent with hysteresis ignores 1 m noise") {
  ElevationTracker e;
  for (int i = 0; i < 200; ++i) {
    e.on_gnss(alt_fix(i * 1000, i % 2 ? 101.f : 100.f));
    e.on_distance(5.0 * i, true);
  }
  CHECK(e.ascent_m() == 0.f);
  CHECK(e.descent_m() == 0.f);
}

TEST_CASE("steady climb") {
  ElevationTracker e;
  for (int i = 0; i <= 600; ++i) {
    e.on_gnss(alt_fix(i * 1000, 300.f + 0.2f * i));
    e.on_distance(5.0 * i, true);
  }
  CHECK(e.ascent_m() >= 115.f);
  CHECK(e.ascent_m() <= 121.f);
  CHECK(e.descent_m() == 0.f);
}

TEST_CASE("climbing while not recording is not counted") {
  ElevationTracker e;
  for (int i = 0; i <= 100; ++i) {
    e.on_gnss(alt_fix(i * 1000, 300.f + 0.5f * i));
    e.on_distance(0, false);
  }
  CHECK(e.ascent_m() == 0.f);
}

TEST_CASE("barometer calibrated to gps") {
  ElevationTracker e;
  for (int i = 0; i < 10; ++i) {
    e.on_baro(BaroSample{i * 1000, 98000.f, 18.f});
    e.on_gnss(alt_fix(i * 1000, 250.f, 1.0f));
  }
  for (int i = 10; i < 20; ++i) {
    e.on_baro(BaroSample{i * 1000, 98000.f, 18.f});
    e.on_gnss(alt_fix(i * 1000, 400.f, 1.0f));  // GPS drifts; baro must win
  }
  REQUIRE(e.altitude_m().has_value());
  CHECK(*e.altitude_m() == doctest::Approx(250.f).epsilon(0.004));
}

TEST_CASE("grade over 50 m") {
  ElevationTracker e;
  for (int i = 0; i <= 40; ++i) {
    e.on_gnss(alt_fix(i * 1000, 0.2f * i));
    e.on_distance(5.0 * i, true);
  }
  REQUIRE(e.grade_pct().has_value());
  CHECK(*e.grade_pct() == doctest::Approx(4.0f).epsilon(0.075));
}

TEST_CASE("grade empty before 50 m of history") {
  ElevationTracker e;
  for (int i = 0; i <= 5; ++i) {
    e.on_gnss(alt_fix(i * 1000, 0.2f * i));
    e.on_distance(5.0 * i, true);
  }
  CHECK_FALSE(e.grade_pct().has_value());
}

TEST_CASE("grade is clamped") {
  ElevationTracker e;
  for (int i = 0; i <= 40; ++i) {
    e.on_gnss(alt_fix(i * 1000, 3.0f * i));
    e.on_distance(5.0 * i, true);
  }
  CHECK(*e.grade_pct() == doctest::Approx(30.0f));
}

namespace {
// A flat ride: the barometer reads 1000 hPa (about 111 m before calibration) and GNSS says
// `gnss_alt` from `gnss_from_s`. Barometer samples stop between `baro_gap_from_s` and
// `baro_gap_to_s`.
ElevationTracker flat_ride(float gnss_alt, float hdop, int seconds, int gnss_from_s = 5,
                           int baro_gap_from_s = -1, int baro_gap_to_s = -1) {
  ElevationTracker e;
  for (int i = 0; i < seconds; ++i) {
    const Millis t = i * 1000;
    if (i < baro_gap_from_s || i >= baro_gap_to_s) e.on_baro(BaroSample{t, 100000.f, 18.f});
    if (i >= gnss_from_s) e.on_gnss(alt_fix(t, gnss_alt, hdop));
    e.on_distance(5.0 * i, true);
  }
  return e;
}
}  // namespace

TEST_CASE("first GNSS altitude after an uncalibrated barometer is not counted as climbing") {
  const ElevationTracker e = flat_ride(500.f, 1.0f, 120);
  CHECK(e.ascent_m() < 1.f);
  CHECK(e.descent_m() < 1.f);
  REQUIRE(e.altitude_m().has_value());
  CHECK(*e.altitude_m() == doctest::Approx(500.f).epsilon(0.004));
}

TEST_CASE("GNSS that never calibrates the barometer adds no climbing at the switch") {
  const ElevationTracker e = flat_ride(500.f, 3.0f, 120);
  CHECK(e.ascent_m() < 1.f);
  CHECK(e.descent_m() < 1.f);
  CHECK(*e.altitude_m() == doctest::Approx(500.f));
}

TEST_CASE("handing over between barometer and GNSS does not count their offset") {
  // Calibrated at 500 m from the first 10 fixes, then GNSS reads 25 m higher. The barometer
  // drops out for 10 s and comes back.
  ElevationTracker e;
  for (int i = 0; i < 120; ++i) {
    const Millis t = i * 1000;
    if (i < 40 || i >= 50) e.on_baro(BaroSample{t, 100000.f, 18.f});
    e.on_gnss(alt_fix(t, i < 15 ? 500.f : 525.f, 1.0f));
    e.on_distance(5.0 * i, true);
  }
  CHECK(e.ascent_m() < 1.f);
  CHECK(e.descent_m() < 1.f);
  CHECK(*e.altitude_m() == doctest::Approx(500.f).epsilon(0.004));
}

TEST_CASE("climbing on GNSS during a barometer dropout is still counted") {
  ElevationTracker e;
  for (int i = 0; i < 20; ++i) {
    e.on_baro(BaroSample{i * 1000, 100000.f, 18.f});
    e.on_gnss(alt_fix(i * 1000, 500.f, 1.0f));
    e.on_distance(5.0 * i, true);
  }
  for (int i = 20; i <= 120; ++i) {  // no barometer: GNSS climbs 50 m
    e.on_gnss(alt_fix(i * 1000, 500.f + 0.5f * (i - 20), 1.0f));
    e.on_distance(5.0 * i, true);
  }
  CHECK(e.ascent_m() > 40.f);
  CHECK(e.ascent_m() < 52.f);
}

TEST_CASE("implausible barometer readings are ignored") {
  ElevationTracker e;
  for (int i = 0; i < 30; ++i) {
    const float pa = i == 12 ? 0.f : (i == 13 ? 250000.f : 100000.f);
    e.on_baro(BaroSample{i * 1000, pa, 18.f});
    e.on_distance(5.0 * i, true);
  }
  CHECK(e.ascent_m() == 0.f);
  CHECK(e.descent_m() == 0.f);
  CHECK(*e.altitude_m() == doctest::Approx(110.9f).epsilon(0.01));
}

namespace {
// A 340 m climb at 0.5 m/s on a calibrated barometer, GNSS reading 3 m high with +-1.5 m of
// noise. The barometer is silent for `off_s` seconds out of every `period_s`.
float climb_with_baro_gaps(int off_s, int period_s) {
  ElevationTracker e;
  const float sea = 101325.f;
  const auto pressure_at = [&](float alt) { return sea * std::pow(1.f - alt / 44330.f, 5.255f); };
  for (int i = 0; i <= 700; ++i) {
    const Millis t = i * 1000;
    const float alt = 200.f + (i < 20 ? 0.f : std::min(340.f, 0.5f * (i - 20)));
    const bool silent = i >= 30 && i % period_s >= period_s - off_s;
    if (!silent) e.on_baro(BaroSample{t, pressure_at(alt), 18.f});
    e.on_gnss(alt_fix(t, alt + 3.f + 1.5f * std::sin(i * 1.7f), 1.0f));
    e.on_distance(5.0 * i, true);
  }
  return e.ascent_m();
}
}  // namespace

TEST_CASE("a barometer that keeps dropping out still counts the whole climb") {
  CHECK(climb_with_baro_gaps(4, 8) == doctest::Approx(340.f).epsilon(0.03));
  CHECK(climb_with_baro_gaps(10, 20) == doctest::Approx(340.f).epsilon(0.03));
  CHECK(climb_with_baro_gaps(30, 60) == doctest::Approx(340.f).epsilon(0.03));
}

TEST_CASE("grade is kept through a barometer dropout") {
  ElevationTracker e;
  for (int i = 0; i <= 200; ++i) {
    const Millis t = i * 1000;
    const float alt = 300.f + 0.4f * i;  // 8 % at 5 m/s
    if (i < 100 || i >= 110) e.on_baro(BaroSample{t, 101325.f * std::pow(1.f - alt / 44330.f, 5.255f), 18.f});
    e.on_gnss(alt_fix(t, alt + 4.f, 1.0f));
    e.on_distance(5.0 * i, true);
    if (i >= 100 && i < 110) {
      // The barometer counts as live for 3 s after its last sample, so the altitude stands
      // still that long and the grade sags a little, but it never goes blank.
      REQUIRE(e.grade_pct().has_value());
      CHECK(*e.grade_pct() > 5.f);
    }
  }
}
