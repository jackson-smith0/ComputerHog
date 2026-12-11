#include <doctest/doctest.h>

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
