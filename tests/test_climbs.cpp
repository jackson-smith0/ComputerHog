#include <doctest/doctest.h>

#include <cmath>

#include "core/nav/climbs.hpp"
#include "nav_fixtures.hpp"

using namespace hog;

namespace {

// A straight course north with elevation from `ele(dist)`, a point every 10 m.
template <typename F>
Course profile(double length, F ele) {
  Course c;
  for (double d = 0; d <= length; d += 10) {
    c.pts.push_back({LatLon{45.0 + d / 111195.0, 7.0}, static_cast<float>(ele(d)), 0});
  }
  finalize_course(c);
  return c;
}

}  // namespace

TEST_CASE("climbs: fixture route has the two climbs") {
  const auto c = parse_course(navfix::read("nav_route.gpx"), "x");
  REQUIRE(c.has_value());
  const auto climbs = find_climbs(*c);
  REQUIRE(climbs.size() == 2);
  CHECK(std::abs((climbs[0].end_m - climbs[0].start_m) - 1200) < 50);
  CHECK(std::abs(climbs[0].avg_grade_pct - 5) < 0.5);
  CHECK(std::abs(climbs[0].gain_m - 60) < 3);
  CHECK(std::abs(climbs[0].start_m - 1000) < 30);
  CHECK(std::abs((climbs[1].end_m - climbs[1].start_m) - 700) < 50);
  CHECK(std::abs(climbs[1].avg_grade_pct - 8) < 0.5);
}

TEST_CASE("climbs: short ramp and 2% drag are not climbs") {
  // 300 m at 10% (too short), then 3 km at 2% (too shallow).
  const auto c = profile(6000, [](double d) {
    if (d < 1000) return 100.0;
    if (d < 1300) return 100.0 + 0.10 * (d - 1000);
    if (d < 2000) return 130.0;
    if (d < 5000) return 130.0 + 0.02 * (d - 2000);
    return 190.0;
  });
  CHECK(find_climbs(c).empty());
}

TEST_CASE("climbs: dip of 6 m inside a climb merges") {
  const auto c = profile(4000, [](double d) {
    if (d < 1000) return 100.0;
    if (d < 1500) return 100.0 + 0.06 * (d - 1000);   // +30
    if (d < 1600) return 130.0 - 0.06 * (d - 1500);   // -6
    if (d < 2200) return 124.0 + 0.06 * (d - 1600);   // +36
    return 160.0;
  });
  const auto climbs = find_climbs(c);
  REQUIRE(climbs.size() == 1);
  CHECK(std::abs(climbs[0].gain_m - 60) < 3);
}

TEST_CASE("climbs: dip of 20 m splits a climb") {
  const auto c = profile(5000, [](double d) {
    if (d < 1000) return 100.0;
    if (d < 1600) return 100.0 + 0.06 * (d - 1000);   // +36
    if (d < 2000) return 136.0 - 0.05 * (d - 1600);   // -20
    if (d < 2600) return 116.0 + 0.06 * (d - 2000);   // +36
    return 152.0;
  });
  CHECK(find_climbs(c).size() == 2);
}

TEST_CASE("climbs: no elevation gives no climbs") {
  const auto c = parse_course(navfix::read("nav_flat_noele.gpx"), "x");
  REQUIRE(c.has_value());
  CHECK(find_climbs(*c).empty());
}

TEST_CASE("climbs: grade bands") {
  CHECK(grade_band(3.9f) == 0);
  CHECK(grade_band(4.f) == 1);
  CHECK(grade_band(6.9f) == 1);
  CHECK(grade_band(7.f) == 2);
  CHECK(grade_band(10.f) == 2);
  CHECK(grade_band(10.1f) == 3);
  CHECK(grade_band(-5.f) == 0);
}
