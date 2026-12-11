#include <doctest/doctest.h>

#include "core/ride/fields.hpp"
#include "core/ride/ride_engine.hpp"

using namespace hog;

namespace {
const LatLon kOrigin{45.0, 7.0};

// Ride `seconds` at 8 m/s with HR 140 and `watts`, one tick per second from t0; returns the next time.
Millis ride(RideEngine& e, Millis t0, int seconds, double* north, int watts = 200) {
  Millis t = t0;
  for (int i = 0; i < seconds; ++i, t += 1000) {
    GnssFix f{};
    f.t = t;
    f.valid = true;
    f.pos = offset_north_m(kOrigin, *north);
    f.speed_mps = 8.0f;
    f.alt_m = 100.f;
    f.hdop = 0.9f;
    f.sats = 12;
    e.on_gnss(f);
    e.on_heart_rate({t, 140});
    e.on_power({t, watts, std::nullopt});
    e.tick(t);
    *north += 8.0;
  }
  return t;
}
}  // namespace

TEST_CASE("lap: three laps add up to the ride") {
  RideEngine e{UserProfile{}};
  e.start(0);
  double north = 0;
  Millis t = ride(e, 0, 601, &north, 200);
  e.lap(t - 1000);
  CHECK(e.snapshot().lap_number == 2);
  t = ride(e, t, 600, &north, 300);
  e.lap(t - 1000);
  t = ride(e, t, 300, &north, 200);
  e.stop(t - 1000);

  const auto& laps = e.laps();
  REQUIRE(laps.size() == 3);
  CHECK(laps[0].index == 0);
  CHECK(laps[0].timer_ms == 600'000);
  CHECK(laps[1].timer_ms == 600'000);
  CHECK(laps[2].timer_ms == 300'000);
  CHECK(laps[0].distance_m == doctest::Approx(4800.0).epsilon(1e-6));
  CHECK(laps[1].distance_m == doctest::Approx(4800.0).epsilon(1e-6));
  CHECK(*laps[1].avg_power == 300);
  CHECK(*laps[1].max_power == 300);
  CHECK(*laps[1].avg_hr == 140);
  CHECK(*laps[1].avg_speed_mps == doctest::Approx(8.0f));
  CHECK_FALSE(laps[0].session_end);
  CHECK(laps[2].session_end);

  double dist = 0;
  Millis timer = 0;
  for (const auto& l : laps) {
    dist += l.distance_m;
    timer += l.timer_ms;
  }
  CHECK(dist == doctest::Approx(e.snapshot().distance_m).epsilon(1e-9));
  CHECK(timer == e.snapshot().moving_ms);
}

TEST_CASE("lap: live lap fields and last lap") {
  RideEngine e{UserProfile{}};
  e.start(0);
  double north = 0;
  Millis t = ride(e, 0, 121, &north, 250);
  auto s = e.snapshot();
  CHECK(s.lap_number == 1);
  CHECK(s.lap_ms == 120'000);
  CHECK(s.lap_distance_m == doctest::Approx(960.0));
  CHECK(*s.lap_avg_power == 250);
  CHECK(*s.lap_avg_heart_rate == 140);
  CHECK(*s.lap_avg_speed_mps == doctest::Approx(8.0f));
  CHECK_FALSE(s.last_lap_ms.has_value());
  CHECK(format_field(FieldId::kLastLapTime, s, Units::kMetric).value == "--");
  CHECK(format_field(FieldId::kLapTime, s, Units::kMetric).value == "2:00");

  e.lap(t - 1000);
  t = ride(e, t, 10, &north, 100);
  s = e.snapshot();
  CHECK(s.lap_number == 2);
  CHECK(s.lap_ms == 10'000);
  CHECK(*s.last_lap_ms == 120'000);
  CHECK(*s.lap_avg_power == 100);
  CHECK(format_field(FieldId::kLapNumber, s, Units::kMetric).value == "2");
  CHECK(format_field(FieldId::kLastLapTime, s, Units::kMetric).value == "2:00");
  CHECK(format_field(FieldId::kLapDistance, s, Units::kMetric).value == "0.08");
  CHECK(format_field(FieldId::kLapAvgPower, s, Units::kMetric).value == "100");
}

TEST_CASE("lap: paused time is not lap time") {
  RideEngine e{UserProfile{}};
  e.start(0);
  double north = 0;
  Millis t = ride(e, 0, 61, &north);
  e.pause(t - 1000);
  for (int i = 0; i < 30; ++i, t += 1000) e.tick(t);
  e.lap(t - 1000);  // lap while paused
  e.resume(t);
  t = ride(e, t, 21, &north);
  e.stop(t - 1000);
  REQUIRE(e.laps().size() == 2);
  CHECK(e.laps()[0].timer_ms == 60'000);
  CHECK(e.laps()[0].elapsed_ms > e.laps()[0].timer_ms);
}

TEST_CASE("lap: ignored before the ride starts, reset clears laps") {
  RideEngine e{UserProfile{}};
  e.lap(0);
  CHECK(e.laps().empty());
  CHECK(e.snapshot().lap_number == 0);
  e.start(0);
  double north = 0;
  Millis t = ride(e, 0, 11, &north);
  e.lap(t - 1000);
  e.stop(t - 1000);
  CHECK(e.laps().size() == 2);
  e.reset();
  CHECK(e.laps().empty());
  CHECK(e.snapshot().state == RideTimer::State::kIdle);
  CHECK(e.snapshot().distance_m == 0.0);
}

TEST_CASE("lap: pressed just before auto-pause never goes negative") {
  RideEngine e{UserProfile{}};
  e.start(0);
  double north = 0;
  Millis t = ride(e, 0, 61, &north);
  // Stop at a light: the speed drops to 0 and auto-pause later back-dates moving time.
  for (int i = 0; i < 8; ++i, t += 1000) {
    GnssFix f{};
    f.t = t;
    f.valid = true;
    f.pos = offset_north_m(kOrigin, north);
    f.speed_mps = 0.f;
    f.alt_m = 100.f;
    f.hdop = 0.9f;
    f.sats = 12;
    e.on_gnss(f);
    e.tick(t);
    if (i == 1) e.lap(t);  // Lap 1 s after slowing, before auto-pause fires
    CHECK(e.snapshot().lap_ms >= 0);
  }
  CHECK(e.snapshot().state == RideTimer::State::kAutoPaused);
  e.stop(t);
  REQUIRE(e.laps().size() == 2);
  CHECK(e.laps()[1].timer_ms >= 0);
  // The split may differ from moving time by at most the 3 s auto-pause delay.
  CHECK(e.laps()[0].timer_ms + e.laps()[1].timer_ms - e.snapshot().moving_ms <= 3000);
}
