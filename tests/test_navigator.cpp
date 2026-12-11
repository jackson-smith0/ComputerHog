#include <doctest/doctest.h>

#include <cmath>

#include "core/io/gpx.hpp"
#include "core/nav/navigator.hpp"
#include "core/replay/replay.hpp"
#include "nav_fixtures.hpp"

using namespace hog;

namespace {

Course route() {
  auto c = parse_course(navfix::read("nav_route.gpx"), "x");
  REQUIRE(c.has_value());
  return std::move(*c);
}

// Rides nav_ride.gpx in the engine up to `until_s`.
void ride(RideEngine& e, int until_s) {
  Replay r{parse_gpx_track(navfix::read_text("nav_ride.gpx"))};
  e.start(0);
  for (int s = 0; s <= until_s; ++s) {
    const Millis t = s * 1000LL;
    r.advance_to(t, e);
    e.tick(t);
  }
}

}  // namespace

TEST_CASE("navigator: engine fills nav fields from fixes") {
  RideEngine e{UserProfile{}};
  e.set_route(route());
  REQUIRE(e.navigator() != nullptr);
  ride(e, 300);
  const auto& s = e.snapshot();
  CHECK(s.nav_active);
  REQUIRE(s.route_remaining_m.has_value());
  CHECK(std::abs(*s.route_remaining_m - (navfix::kRouteLength - 2400)) < 30);
  CHECK(std::abs(s.route_along_m - 2400) < 30);
  REQUIRE(s.turn_distance_m.has_value());
  CHECK(std::abs(*s.turn_distance_m - 2000) < 30);
  CHECK(s.next_cue == CueKind::kRight);
  CHECK(s.cue_after == CueKind::kLeft);
  REQUIRE(s.route_ascent_remaining_m.has_value());
  CHECK(std::abs(*s.route_ascent_remaining_m - 56) < 4);
  CHECK_FALSE(s.off_course);
  REQUIRE(s.heading_deg.has_value());
  REQUIRE(s.rider_pos.has_value());
  CHECK(std::abs(s.rider_pos->lat_deg - e.navigator()->course().pts.front().pos.lat_deg) > 0.01);
}

TEST_CASE("navigator: eta from average speed") {
  RideEngine e{UserProfile{}};
  e.set_route(route());
  ride(e, 300);
  const auto& s = e.snapshot();
  REQUIRE(s.utc_s.has_value());
  REQUIRE(s.avg_speed_mps.has_value());
  REQUIRE(s.eta_utc_s.has_value());
  const double expect = static_cast<double>(*s.utc_s) + *s.route_remaining_m / *s.avg_speed_mps;
  CHECK(std::abs(static_cast<double>(*s.eta_utc_s) - expect) < 2);
}

TEST_CASE("navigator: climb fields inside a climb only") {
  RideEngine e{UserProfile{}};
  e.set_route(route());
  ride(e, 100);  // 800 m: before climb 1
  CHECK_FALSE(e.snapshot().climb_remaining_m.has_value());
  CHECK_FALSE(e.snapshot().climb_ascent_left_m.has_value());
  RideEngine e2{UserProfile{}};
  e2.set_route(route());
  ride(e2, 200);  // 1600 m: halfway up climb 1
  REQUIRE(e2.snapshot().climb_remaining_m.has_value());
  CHECK(std::abs(*e2.snapshot().climb_remaining_m - 600) < 40);
  REQUIRE(e2.snapshot().climb_ascent_left_m.has_value());
  CHECK(std::abs(*e2.snapshot().climb_ascent_left_m - 30) < 3);
  const Climb* cl = e2.navigator()->current_or_next_climb();
  REQUIRE(cl != nullptr);
  CHECK(std::abs(cl->gain_m - 60) < 3);
}

TEST_CASE("navigator: no route means every nav field is empty") {
  RideEngine e{UserProfile{}};
  ride(e, 60);
  const auto& s = e.snapshot();
  CHECK_FALSE(s.nav_active);
  CHECK_FALSE(s.route_remaining_m.has_value());
  CHECK_FALSE(s.turn_distance_m.has_value());
  CHECK_FALSE(s.next_cue.has_value());
  CHECK_FALSE(s.eta_utc_s.has_value());
  CHECK_FALSE(s.off_course);
  CHECK(e.navigator() == nullptr);
}

TEST_CASE("navigator: stopping navigation and reset") {
  RideEngine e{UserProfile{}};
  e.set_route(route());
  ride(e, 30);
  e.reset();
  CHECK(e.navigator() != nullptr);  // a new ride on the same route
  e.set_route(std::nullopt);
  e.tick(31000);
  CHECK(e.navigator() == nullptr);
  CHECK_FALSE(e.snapshot().nav_active);
}
