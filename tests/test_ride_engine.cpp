#include <doctest/doctest.h>

#include <cmath>

#include "core/ride/ride_engine.hpp"
#include "core/util/geo.hpp"

using namespace hog;

namespace {
const LatLon kOrigin{45.0, 7.0};

GnssFix fix_at(Millis t, double north_m) {
  GnssFix f{};
  f.t = t;
  f.valid = true;
  f.pos = offset_north_m(kOrigin, north_m);
  f.speed_mps = 8.0f;
  f.alt_m = 100.f;
  f.hdop = 0.9f;
  f.sats = 12;
  return f;
}

// Ride `seconds` at 8 m/s from t0 with HR and power; returns the next time.
Millis ride(RideEngine& e, Millis t0, int seconds, double* north, bool hr = true) {
  Millis t = t0;
  for (int i = 0; i < seconds; ++i, t += 1000) {
    e.on_gnss(fix_at(t, *north));
    if (hr) e.on_heart_rate({t, 140});
    e.on_power({t, 200, std::nullopt});
    e.tick(t);
    *north += 8.0;
  }
  return t;
}
}  // namespace

TEST_CASE("idle engine shows no live metrics") {
  RideEngine e{UserProfile{}};
  e.tick(0);
  const auto& s = e.snapshot();
  CHECK(s.state == RideTimer::State::kIdle);
  CHECK_FALSE(s.speed_mps.has_value());
  CHECK_FALSE(s.heart_rate.has_value());
  CHECK(s.distance_m == 0.0);
  CHECK_FALSE(s.gps_fix);
}

TEST_CASE("start, ride 60 s at 8 m/s with HR 140 and 200 W") {
  RideEngine e{UserProfile{}};
  e.start(0);
  double north = 0;
  ride(e, 0, 61, &north);
  const auto& s = e.snapshot();
  CHECK(s.state == RideTimer::State::kRunning);
  CHECK(s.distance_m == doctest::Approx(480.0).epsilon(1e-6));
  CHECK(*s.avg_power == 200);
  CHECK(*s.power_3s == 200);
  CHECK(*s.power_instant == 200);
  CHECK(*s.heart_rate == 140);
  CHECK(*s.hr_zone == 2);
  CHECK(*s.power_zone == 2);
  CHECK(*s.speed_mps == doctest::Approx(8.0f));
  CHECK(*s.avg_speed_mps == doctest::Approx(8.0f));
  CHECK(s.moving_ms == 60000);
  CHECK(s.gps_fix);
  CHECK(s.hr_connected);
  CHECK(s.power_connected);
  CHECK(*s.altitude_m == doctest::Approx(100.f));
}

TEST_CASE("hr strap disconnect shows -- but keeps average") {
  RideEngine e{UserProfile{}};
  e.start(0);
  double north = 0;
  Millis t = ride(e, 0, 31, &north);
  t = ride(e, t, 4, &north, false);
  const auto& s = e.snapshot();
  CHECK_FALSE(s.heart_rate.has_value());
  CHECK_FALSE(s.hr_zone.has_value());
  CHECK_FALSE(s.hr_connected);
  CHECK(*s.avg_heart_rate == 140);
}

TEST_CASE("cadence falls back to power meter") {
  RideEngine e{UserProfile{}};
  e.start(0);
  e.on_power({0, 210, 88.f});
  e.tick(0);
  CHECK(*e.snapshot().cadence_rpm == doctest::Approx(88.f));
  e.on_cadence({500, 92.f});
  e.tick(1000);
  CHECK(*e.snapshot().cadence_rpm == doctest::Approx(92.f));
  CHECK(e.snapshot().cadence_connected);
}

TEST_CASE("utc advances between fixes") {
  RideEngine e{UserProfile{}};
  GnssFix f = fix_at(1000, 0);
  f.utc_s = 1'700'000'000;
  e.on_gnss(f);
  e.tick(3500);
  CHECK(*e.snapshot().utc_s == 1'700'000'002);
}

TEST_CASE("the clock comes from the RTC until GNSS time arrives") {
  RideEngine e{UserProfile{}};
  e.tick(500);
  CHECK_FALSE(e.snapshot().utc_s.has_value());
  e.set_clock(1'800'000'000, 1000);
  e.tick(4000);
  CHECK(*e.snapshot().utc_s == 1'800'000'003);
  GnssFix f = fix_at(5000, 0);
  f.utc_s = 1'800'000'100;  // the RTC was 96 s slow
  e.on_gnss(f);
  e.tick(6000);
  CHECK(*e.snapshot().utc_s == 1'800'000'101);
  e.set_clock(1'800'000'000, 7000);  // a later RTC reading does not override GNSS
  e.tick(7000);
  CHECK(*e.snapshot().utc_s == 1'800'000'102);
}

TEST_CASE("an invalid fix with a time does not replace the RTC clock") {
  // Indoors a receiver sends RMC with status V and a date and time it may not trust yet.
  RideEngine e{UserProfile{}};
  e.set_clock(1'800'000'000, 0);
  GnssFix f = fix_at(1000, 0);
  f.valid = false;
  f.utc_s = 1'700'000'000;
  e.on_gnss(f);
  e.tick(2000);
  CHECK(*e.snapshot().utc_s == 1'800'000'002);
}

TEST_CASE("the RTC clock survives reset") {
  RideEngine e{UserProfile{}};
  e.set_clock(1'800'000'000, 0);
  e.reset();
  e.tick(2000);
  CHECK(*e.snapshot().utc_s == 1'800'000'002);
}

TEST_CASE("the clock correction and manual time survive reset") {
  RideEngine e{UserProfile{}};
  e.set_clock(1'780'000'000, 0);
  e.set_gps_time(false);
  e.set_clock_adjust(3600);
  e.tick(1000);
  CHECK(*e.snapshot().utc_s == 1'780'003'601);
  e.reset();
  e.tick(2000);
  CHECK(*e.snapshot().utc_s == 1'780'003'602);
}

TEST_CASE("pause stops distance accumulation") {
  RideEngine e{UserProfile{}};
  e.start(0);
  double north = 0;
  Millis t = ride(e, 0, 11, &north);
  e.pause(t);
  CHECK(e.snapshot().state == RideTimer::State::kPaused);
  ride(e, t, 10, &north);
  CHECK(e.snapshot().distance_m == doctest::Approx(80.0).epsilon(1e-6));
  CHECK_FALSE(e.snapshot().avg_power.value_or(0) != 200);
}

TEST_CASE("battery passes through") {
  RideEngine e{UserProfile{}};
  e.set_battery_pct(76);
  e.tick(0);
  CHECK(*e.snapshot().battery_pct == 76);
}

TEST_CASE("hr strap without skin contact sending 0 bpm shows --, not 0") {
  RideEngine e{UserProfile{}};
  e.start(0);
  double north = 0;
  Millis t = ride(e, 0, 30, &north);
  for (int i = 0; i < 4; ++i, t += 1000) {
    e.on_gnss(fix_at(t, north));
    e.on_heart_rate({t, 0});
    e.tick(t);
    north += 8.0;
  }
  const auto& s = e.snapshot();
  CHECK_FALSE(s.heart_rate.has_value());
  CHECK_FALSE(s.hr_zone.has_value());
  CHECK(*s.avg_heart_rate == 140);
}

namespace {
// Rides at 8 m/s with 300 W for `moving_s`, then stands still with 0 W (and HR 100) for
// `stopped_s`, so auto-pause fires after its 3 s delay.
Millis ride_then_stop(RideEngine& e, Millis t, int moving_s, int stopped_s, double& north) {
  for (int i = 0; i < moving_s; ++i, t += 1000, north += 8.0) {
    e.on_gnss(fix_at(t, north));
    e.on_heart_rate({t, 150});
    e.on_power({t, 300, std::nullopt});
    e.tick(t);
  }
  for (int i = 0; i < stopped_s; ++i, t += 1000) {
    GnssFix f = fix_at(t, north);
    f.speed_mps = 0.f;
    e.on_gnss(f);
    e.on_heart_rate({t, 100});
    e.on_power({t, 0, std::nullopt});
    e.tick(t);
  }
  return t;
}
}  // namespace

TEST_CASE("auto-pause delay seconds are left out of averages and laps like moving time") {
  RideEngine e{UserProfile{}};
  e.start(0);
  double north = 0;
  const Millis t = ride_then_stop(e, 0, 60, 10, north);
  const auto& s = e.snapshot();
  REQUIRE(s.state == RideTimer::State::kAutoPaused);
  CHECK(s.moving_ms == doctest::Approx(60000).epsilon(0.02));
  CHECK(*s.avg_power == 300);
  CHECK(*s.avg_heart_rate == 150);
  const LapSummary lap = e.current_lap();
  CHECK(*lap.avg_power == 300);
  CHECK(lap.timer_ms == s.moving_ms);
  (void)t;
}

TEST_CASE("slowing down without stopping keeps those seconds") {
  RideEngine e{UserProfile{}};
  e.start(0);
  double north = 0;
  Millis t = ride_then_stop(e, 0, 30, 2, north);  // 2 s slow: shorter than the delay
  REQUIRE(e.snapshot().state == RideTimer::State::kRunning);
  t = ride_then_stop(e, t, 30, 0, north);
  const auto& s = e.snapshot();
  CHECK(s.state == RideTimer::State::kRunning);
  // 62 s of riding, two of them at 0 W: all counted.
  CHECK(*s.avg_power == static_cast<int>(std::lround(60 * 300 / 62.0)));
  CHECK(*e.current_lap().avg_power == *s.avg_power);
}

TEST_CASE("a new ride starts the loaded route afresh") {
  // A 2 km route north from the origin, ridden to its end.
  Course c;
  c.name = "north";
  for (int i = 0; i <= 200; ++i) {
    CoursePoint p;
    p.pos = offset_north_m(kOrigin, i * 10.0);
    p.dist_m = i * 10.0;
    c.pts.push_back(p);
  }
  RideEngine e{UserProfile{}};
  e.set_route(std::move(c));
  e.start(0);
  double north = 0;
  Millis t = ride(e, 0, 252, &north);
  REQUIRE(e.navigator()->tracker().state().finished);
  e.stop(t);
  e.reset();
  REQUIRE(e.navigator() != nullptr);
  CHECK(e.navigator()->course().name == "north");
  CHECK_FALSE(e.navigator()->tracker().state().finished);
  CHECK_FALSE(e.navigator()->tracker().state().on_route_known);
}

TEST_CASE("charging passes through and survives reset") {
  RideEngine e{UserProfile{}};
  e.tick(0);
  CHECK_FALSE(e.snapshot().charging);
  e.set_charging(true);
  e.tick(1000);
  CHECK(e.snapshot().charging);
  e.reset();
  e.tick(2000);
  CHECK(e.snapshot().charging);
}

TEST_CASE("standing still with a wandering fix: no distance, auto-pause, no average speed") {
  // Indoors after Start: the fix wanders a few metres a second, Doppler near 0.
  RideEngine e{UserProfile{}};
  e.start(0);
  const double wander[] = {0, 3.5, -2.0, 4.0, 1.0, -3.0, 2.5, -1.5, 3.0, 0.5};
  for (int i = 0; i < 10; ++i) {
    GnssFix f = fix_at(i * 1000, wander[i]);
    f.speed_mps = 0.2f;
    e.on_gnss(f);
    e.tick(i * 1000);
  }
  CHECK(e.snapshot().distance_m == doctest::Approx(0.0));
  CHECK(e.snapshot().state == RideTimer::State::kAutoPaused);
  CHECK((!e.snapshot().avg_speed_mps || *e.snapshot().avg_speed_mps == doctest::Approx(0.0f)));
}

TEST_CASE("without a route the engine still gives the map a position and a heading") {
  hog::RideEngine e{hog::UserProfile{}};
  hog::GnssFix f;
  f.valid = true;
  f.t = 0;
  f.pos = {42.0, -71.0};
  e.on_gnss(f);
  e.tick(0);
  REQUIRE(e.snapshot().rider_pos.has_value());
  CHECK(e.snapshot().rider_pos->lat_deg == doctest::Approx(42.0));
  CHECK_FALSE(e.snapshot().heading_deg.has_value());  // not known from one fix
  // 20 m north, slowly and without a course: the direction of travel.
  f.t = 10000;
  f.pos = hog::offset_north_m({42.0, -71.0}, 20);
  e.on_gnss(f);
  e.tick(10000);
  REQUIRE(e.snapshot().heading_deg.has_value());
  CHECK(*e.snapshot().heading_deg == doctest::Approx(0.0).epsilon(0.01));
  // Moving with a course from the receiver: that course.
  f.t = 11000;
  f.speed_mps = 6.f;
  f.course_deg = 90.f;
  e.on_gnss(f);
  e.tick(11000);
  CHECK(*e.snapshot().heading_deg == doctest::Approx(90.0));
  // A new ride keeps them.
  e.reset();
  e.tick(12000);
  CHECK(e.snapshot().rider_pos.has_value());
  CHECK(*e.snapshot().heading_deg == doctest::Approx(90.0));
}
