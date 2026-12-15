#include <doctest/doctest.h>

#include "hal/input.hpp"

using hog::Action;
using hog::ButtonDecoder;
using hog::Key;
using hog::Press;
using State = hog::RideTimer::State;

TEST_CASE("short press emits on release") {
  ButtonDecoder d;
  CHECK_FALSE(d.update(Key::kPower, true, 0).has_value());
  CHECK_FALSE(d.poll(200).has_value());
  auto e = d.update(Key::kPower, false, 250);
  REQUIRE(e.has_value());
  CHECK(e->key == Key::kPower);
  CHECK(e->press == Press::kShort);
}

TEST_CASE("long press fires once at 1000 ms while held") {
  ButtonDecoder d;
  d.update(Key::kStart, true, 100);
  CHECK_FALSE(d.poll(1099).has_value());
  auto e = d.poll(1100);
  REQUIRE(e.has_value());
  CHECK(e->key == Key::kStart);
  CHECK(e->press == Press::kLong);
  CHECK_FALSE(d.poll(1500).has_value());
  CHECK_FALSE(d.poll(3000).has_value());
  CHECK_FALSE(d.update(Key::kStart, false, 3100).has_value());
}

TEST_CASE("long press can fire from update") {
  ButtonDecoder d;
  d.update(Key::kLap, true, 0);
  auto e = d.update(Key::kLap, false, 1200);  // release seen late, no poll in between
  REQUIRE(e.has_value());
  CHECK(e->press == Press::kLong);
}

TEST_CASE("bounce under 30 ms is ignored") {
  ButtonDecoder d;
  d.update(Key::kLap, true, 0);
  CHECK_FALSE(d.update(Key::kLap, false, 29).has_value());
  d.update(Key::kLap, true, 100);
  auto e = d.update(Key::kLap, false, 130);
  REQUIRE(e.has_value());
  CHECK(e->press == Press::kShort);
}

TEST_CASE("two keys interleaved") {
  ButtonDecoder d;
  d.update(Key::kPower, true, 0);
  d.update(Key::kLap, true, 100);
  auto a = d.update(Key::kPower, false, 300);
  REQUIRE(a.has_value());
  CHECK(a->key == Key::kPower);
  CHECK(a->press == Press::kShort);
  auto b = d.poll(1100);
  REQUIRE(b.has_value());
  CHECK(b->key == Key::kLap);
  CHECK(b->press == Press::kLong);
  CHECK_FALSE(d.update(Key::kLap, false, 1300).has_value());
}

TEST_CASE("repeated down without release does not restart the hold") {
  ButtonDecoder d;
  d.update(Key::kPower, true, 0);
  d.update(Key::kPower, true, 500);
  auto e = d.poll(1000);
  REQUIRE(e.has_value());
  CHECK(e->press == Press::kLong);
}

TEST_CASE("mapping table") {
  auto m = [](Key k, Press p, State s) { return hog::map_button({k, p}, s); };
  for (State s : {State::kIdle, State::kRunning, State::kAutoPaused, State::kPaused,
                  State::kStopped}) {
    CHECK(m(Key::kPower, Press::kShort, s) == Action::kNone);
    CHECK(m(Key::kPower, Press::kLong, s) == Action::kPowerMenu);
    CHECK(m(Key::kStart, Press::kShort, s) == Action::kStartPause);
  }
  CHECK(m(Key::kLap, Press::kLong, State::kIdle) == Action::kHome);
  CHECK(m(Key::kLap, Press::kLong, State::kStopped) == Action::kHome);
  CHECK(m(Key::kLap, Press::kLong, State::kRunning) == Action::kNextPage);
  CHECK(m(Key::kLap, Press::kLong, State::kAutoPaused) == Action::kNextPage);
  CHECK(m(Key::kLap, Press::kLong, State::kPaused) == Action::kNextPage);
  CHECK(m(Key::kLap, Press::kShort, State::kRunning) == Action::kLap);
  CHECK(m(Key::kLap, Press::kShort, State::kAutoPaused) == Action::kLap);
  CHECK(m(Key::kLap, Press::kShort, State::kPaused) == Action::kLap);
  CHECK(m(Key::kLap, Press::kShort, State::kIdle) == Action::kPrevPage);
  CHECK(m(Key::kLap, Press::kShort, State::kStopped) == Action::kPrevPage);
  CHECK(m(Key::kStart, Press::kLong, State::kIdle) == Action::kNone);
  CHECK(m(Key::kStart, Press::kLong, State::kRunning) == Action::kStopRide);
  CHECK(m(Key::kStart, Press::kLong, State::kAutoPaused) == Action::kStopRide);
  CHECK(m(Key::kStart, Press::kLong, State::kPaused) == Action::kStopRide);
  CHECK(m(Key::kStart, Press::kLong, State::kStopped) == Action::kStopRide);
}
