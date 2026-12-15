#include <doctest/doctest.h>

#include "core/ride/distance.hpp"
#include "core/util/geo.hpp"

using namespace hog;

namespace {
const LatLon kOrigin{45.0, 7.0};

GnssFix fix_at(Millis t, double north_m, float speed = 8.0f) {
  GnssFix f{};
  f.t = t;
  f.valid = true;
  f.pos = offset_north_m(kOrigin, north_m);
  f.speed_mps = speed;
  f.hdop = 0.9f;
  f.sats = 12;
  return f;
}
}  // namespace

TEST_CASE("gnss distance along a straight line") {
  DistanceTracker d;
  for (int i = 0; i < 100; ++i) d.on_gnss(fix_at(i * 1000, 8.0 * i), true);
  CHECK(d.distance_m() == doctest::Approx(792.0).epsilon(1e-6));
  CHECK(*d.speed_mps(99000) == doctest::Approx(8.0f));
  CHECK(d.max_speed_mps() == doctest::Approx(8.0f));
}

TEST_CASE("single glitch fix 2 km away is ignored") {
  DistanceTracker d;
  for (int i = 0; i < 100; ++i) {
    d.on_gnss(fix_at(i * 1000, 8.0 * i), true);
    if (i == 50) d.on_gnss(fix_at(50500, 2000.0), true);
  }
  CHECK(d.distance_m() == doctest::Approx(792.0).epsilon(1e-6));
}

TEST_CASE("re-anchors after five rejected fixes") {
  DistanceTracker d;
  for (int i = 0; i < 10; ++i) d.on_gnss(fix_at(i * 1000, 8.0 * i), true);
  for (int i = 10; i <= 20; ++i) d.on_gnss(fix_at(i * 1000, 5000.0 + 8.0 * (i - 10)), true);
  // 9 segments before the jump, fixes 10-14 rejected, 15 re-anchors, 16-20 add 5 segments.
  CHECK(d.distance_m() == doctest::Approx(14 * 8.0).epsilon(1e-6));
}

TEST_CASE("invalid and poor hdop fixes add nothing") {
  DistanceTracker d;
  for (int i = 0; i < 20; ++i) {
    GnssFix f = fix_at(i * 1000, 8.0 * i);
    if (i >= 10 && i < 13) f.valid = false;
    if (i >= 13 && i < 15) {
      f.hdop = 8.0f;
      f.pos = offset_north_m(kOrigin, 900.0);  // garbage position with poor precision
    }
    d.on_gnss(f, true);
  }
  CHECK(d.distance_m() == doctest::Approx(19 * 8.0).epsilon(1e-6));
}

TEST_CASE("wheel sensor wins while fresh") {
  DistanceTracker d;
  for (int i = 0; i < 10; ++i) {
    d.on_gnss(fix_at(i * 1000, 8.0 * i), true);
    d.on_wheel(SpeedSample{i * 1000, 9.0f, 9.0f}, true);
  }
  CHECK(*d.speed_mps(9500) == doctest::Approx(9.0f));
  CHECK(d.distance_m() == doctest::Approx(90.0).epsilon(1e-6));
}

TEST_CASE("falls back to gnss after wheel goes stale") {
  DistanceTracker d;
  for (int i = 0; i <= 10; ++i) d.on_wheel(SpeedSample{i * 1000, 9.0f, 9.0f}, true);
  for (int i = 11; i <= 13; ++i) d.on_gnss(fix_at(i * 1000, 8.0 * i), true);
  CHECK(*d.speed_mps(13001) == doctest::Approx(8.0f));
}

TEST_CASE("speed goes empty when every source is stale") {
  DistanceTracker d;
  d.on_gnss(fix_at(0, 0), true);
  CHECK(d.speed_mps(2000).has_value());
  CHECK_FALSE(d.speed_mps(3001).has_value());
}

TEST_CASE("no data gives empty speed") {
  DistanceTracker d;
  CHECK_FALSE(d.speed_mps(5000).has_value());
  CHECK(d.distance_m() == 0.0);
}

TEST_CASE("a stationary fix wandering around adds no distance and reads 0 km/h") {
  // Indoors or at a stop: the position jumps a few metres each second, Doppler says ~0.
  DistanceTracker d;
  const double wander[] = {0, 3.5, -2.0, 4.0, 1.0, -3.0, 2.5, -1.5, 3.0, 0.5};
  for (int i = 0; i < 10; ++i) d.on_gnss(fix_at(i * 1000, wander[i], 0.2f), true);
  CHECK(d.distance_m() == doctest::Approx(0.0));
  CHECK(*d.speed_mps(9000) == doctest::Approx(0.0f));
  CHECK(d.max_speed_mps() == doctest::Approx(0.0f));
}

TEST_CASE("without a speed field, steps under 3 m are wander, not distance") {
  DistanceTracker d;
  const double wander[] = {0, 1.5, -1.0, 2.0, 0.5, -1.5};
  for (int i = 0; i < 6; ++i) {
    GnssFix f = fix_at(i * 1000, wander[i]);
    f.speed_mps.reset();
    d.on_gnss(f, true);
  }
  CHECK(d.distance_m() == doctest::Approx(0.0));
  CHECK(*d.speed_mps(5000) == doctest::Approx(0.0f));
}

TEST_CASE("slow movement read as stationary is still counted once it shows") {
  // Creeping at 0.4 m/s for 10 s (Doppler under the threshold), then riding off at 4 m/s:
  // the anchor stays at the start, so the 4 m crept are in the first real step.
  DistanceTracker d;
  for (int i = 0; i <= 10; ++i) d.on_gnss(fix_at(i * 1000, 0.4 * i, 0.4f), true);
  CHECK(d.distance_m() == doctest::Approx(0.0));
  for (int i = 11; i <= 20; ++i) d.on_gnss(fix_at(i * 1000, 4.0 + 4.0 * (i - 10), 4.0f), true);
  CHECK(d.distance_m() == doctest::Approx(44.0).epsilon(1e-6));
}

TEST_CASE("gnss speed falls back to implied speed when the fix has none") {
  DistanceTracker d;
  GnssFix a = fix_at(0, 0);
  GnssFix b = fix_at(2000, 12.0);
  a.speed_mps.reset();
  b.speed_mps.reset();
  d.on_gnss(a, true);
  d.on_gnss(b, true);
  CHECK(*d.speed_mps(2000) == doctest::Approx(6.0f));
}

TEST_CASE("not recording accumulates nothing but still reports speed") {
  DistanceTracker d;
  for (int i = 0; i < 10; ++i) d.on_gnss(fix_at(i * 1000, 8.0 * i, 8.0f), false);
  CHECK(d.distance_m() == 0.0);
  CHECK(d.max_speed_mps() == 0.0f);
  CHECK(*d.speed_mps(9000) == doctest::Approx(8.0f));
}

TEST_CASE("an implausible gnss speed field does not set max speed") {
  DistanceTracker d;
  d.on_gnss(fix_at(0, 0), true);
  d.on_gnss(fix_at(1000, 8.0, 120.0f), true);  // receiver reports 432 km/h for one fix
  d.on_gnss(fix_at(2000, 16.0), true);
  CHECK(d.max_speed_mps() == doctest::Approx(8.0f));
}

namespace {
// 100 s at 4 wheel revolutions a second (8.42 m/s), with the wheel sensor silent from `gap_from`
// for `gap_s` seconds. GNSS, when there is any, gives a fix every second along the same line.
double ride_with_wheel_gap(int gap_from, int gap_s, bool with_gnss) {
  constexpr double kCirc = 2.105;
  DistanceTracker d;
  for (int s = 0; s <= 100; ++s) {
    const Millis t = s * 1000;
    if (with_gnss) d.on_gnss(fix_at(t, s * 4 * kCirc, 8.42f), true);
    const bool silent = s > gap_from && s < gap_from + gap_s;
    if (s > 0 && !silent) {
      const int since = s - (s == gap_from + gap_s ? gap_s : 1);
      d.on_wheel(SpeedSample{t, 8.42f, static_cast<float>((s - since) * 4 * kCirc)}, true);
    }
  }
  return d.distance_m();
}
}  // namespace

TEST_CASE("a wheel sensor gap is counted once, with or without gnss") {
  const double truth = 100 * 4 * 2.105;  // 842 m
  for (const int gap : {4, 29}) {
    for (const bool gnss : {true, false}) {
      CAPTURE(gap);
      CAPTURE(gnss);
      CHECK(ride_with_wheel_gap(40, gap, gnss) == doctest::Approx(truth).epsilon(0.002));
    }
  }
}
