#include <doctest/doctest.h>

#include "core/ride/ride_timer.hpp"

using hog::AutoPauseConfig;
using hog::Millis;
using hog::RideTimer;

TEST_CASE("elapsed and moving equal while riding") {
  RideTimer t{{}};
  t.start(0);
  for (Millis ms = 0; ms <= 10000; ms += 1000) t.update(ms, 8.0f);
  CHECK(t.elapsed_ms(10000) == 10000);
  CHECK(t.moving_ms(10000) == 10000);
}

TEST_CASE("auto pause backdates moving time and resumes") {
  RideTimer t{{}};
  t.start(0);
  t.update(0, 8.0f);
  t.update(5000, 8.0f);
  for (Millis ms = 6000; ms <= 20000; ms += 1000) t.update(ms, 0.0f);
  CHECK(t.state() == RideTimer::State::kAutoPaused);
  CHECK(t.moving_ms(20000) == 6000);
  t.update(21000, 2.0f);
  CHECK(t.state() == RideTimer::State::kRunning);
  CHECK(t.moving_ms(25000) == 10000);
  CHECK(t.elapsed_ms(25000) == 25000);
}

TEST_CASE("slow speed between thresholds does not resume") {
  RideTimer t{{}};
  t.start(0);
  for (Millis ms = 0; ms <= 5000; ms += 1000) t.update(ms, 0.0f);
  CHECK(t.state() == RideTimer::State::kAutoPaused);
  t.update(6000, 1.2f);
  CHECK(t.state() == RideTimer::State::kAutoPaused);
}

TEST_CASE("manual pause is not auto resumed") {
  RideTimer t{{}};
  t.start(0);
  t.update(1000, 8.0f);
  t.pause(2000);
  t.update(3000, 9.0f);
  CHECK(t.state() == RideTimer::State::kPaused);
  CHECK(t.moving_ms(10000) == 2000);
  t.resume(10000);
  CHECK(t.moving_ms(11000) == 3000);
}

TEST_CASE("manual pause from auto pause keeps moving time") {
  RideTimer t{{}};
  t.start(0);
  for (Millis ms = 0; ms <= 10000; ms += 1000) t.update(ms, ms < 4000 ? 8.0f : 0.0f);
  CHECK(t.state() == RideTimer::State::kAutoPaused);
  t.pause(11000);
  CHECK(t.state() == RideTimer::State::kPaused);
  CHECK(t.moving_ms(12000) == 4000);
}

TEST_CASE("start before any speed is known") {
  RideTimer t{{}};
  t.start(0);
  t.update(5000, std::nullopt);
  CHECK(t.state() == RideTimer::State::kRunning);
  CHECK(t.moving_ms(5000) == 5000);
}

TEST_CASE("double start and stop are idempotent") {
  RideTimer t{{}};
  t.start(0);
  t.start(500);
  t.stop(1000);
  t.stop(2000);
  CHECK(t.elapsed_ms(5000) == 1000);
  CHECK(t.moving_ms(5000) == 1000);
  CHECK(t.state() == RideTimer::State::kStopped);
  CHECK_FALSE(t.is_recording());
}

TEST_CASE("idle timer reads zero") {
  RideTimer t{{}};
  t.update(1000, 8.0f);
  CHECK(t.state() == RideTimer::State::kIdle);
  CHECK(t.elapsed_ms(5000) == 0);
  CHECK(t.moving_ms(5000) == 0);
}

TEST_CASE("auto pause disabled") {
  AutoPauseConfig c;
  c.enabled = false;
  RideTimer t{c};
  t.start(0);
  for (Millis ms = 0; ms <= 10000; ms += 1000) t.update(ms, 0.0f);
  CHECK(t.state() == RideTimer::State::kRunning);
  CHECK(t.is_recording());
}
