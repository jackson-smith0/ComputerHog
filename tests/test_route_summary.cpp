#include <doctest/doctest.h>

#include <cmath>

#include "core/nav/route_summary.hpp"
#include "nav_fixtures.hpp"

using namespace hog;

namespace {

// A straight route 1 km north from (42.0, -71.0), in 11 points.
Course north_km() {
  Course c;
  for (int i = 0; i <= 10; ++i) c.pts.push_back({offset_north_m({42.0, -71.0}, i * 100.0), std::nullopt, 0});
  finalize_course(c);
  return c;
}

RouteEntry entry(const std::string& path, std::optional<LatLon> start, bool readable = true) {
  RouteEntry e;
  e.path = path;
  e.name = path;
  e.start = start;
  e.readable = readable;
  return e;
}

}  // namespace

TEST_CASE("summary: outline is evenly spaced with both ends") {
  const Course c = north_km();
  const std::vector<LatLon> o = route_outline(c, 5);
  REQUIRE(o.size() == 5);
  CHECK(haversine_m(o.front(), c.pts.front().pos) < 0.5);
  CHECK(haversine_m(o.back(), c.pts.back().pos) < 0.5);
  CHECK(std::abs(haversine_m(o[0], o[1]) - 250) < 1);
  CHECK(std::abs(haversine_m(o[2], o[3]) - 250) < 1);
  CHECK(route_outline(c, 40).size() == c.pts.size());  // never more than the route has
  CHECK(route_outline(Course{}, 5).empty());
}

TEST_CASE("summary: nearest point on the route") {
  const Course c = north_km();
  // 300 m east of the point 450 m along.
  const LatLon mid = offset_north_m({42.0, -71.0}, 450);
  const LatLon east{mid.lat_deg, mid.lon_deg + 300 / (111320.0 * std::cos(42.0 * M_PI / 180))};
  const auto n = nearest_on_route(c, east);
  REQUIRE(n.has_value());
  CHECK(std::abs(n->off_m - 300) < 2);
  CHECK(std::abs(n->along_m - 450) < 2);
  CHECK(haversine_m(n->at, mid) < 2);
  // Before the start: the start is nearest.
  const auto before = nearest_on_route(c, offset_north_m({42.0, -71.0}, -500));
  REQUIRE(before.has_value());
  CHECK(std::abs(before->off_m - 500) < 2);
  CHECK(before->along_m < 1);
  CHECK_FALSE(nearest_on_route(Course{}, mid).has_value());
}

TEST_CASE("summary: the route followed first, then nearest start, unreadable last") {
  const LatLon here{42.0, -71.0};
  std::vector<RouteEntry> r{
      entry("far", offset_north_m(here, 9000)),
      entry("broken", std::nullopt, false),
      entry("near", offset_north_m(here, 300)),
      entry("followed", offset_north_m(here, 50000)),
      entry("mid", offset_north_m(here, 2000)),
  };
  order_routes(r, here, "followed");
  CHECK(r[0].path == "followed");
  CHECK(r[1].path == "near");
  CHECK(r[2].path == "mid");
  CHECK(r[3].path == "far");
  CHECK(r[4].path == "broken");

  // Without a position the order (by name, from the library) is kept, after the one followed.
  std::vector<RouteEntry> s{entry("a", here), entry("b", here), entry("c", here)};
  order_routes(s, std::nullopt, "c");
  CHECK(s[0].path == "c");
  CHECK(s[1].path == "a");
  CHECK(s[2].path == "b");

  // ... and unreadable routes still go last.
  RouteEntry bad;
  bad.path = "0bad";
  std::vector<RouteEntry> t{bad, entry("z", here)};
  order_routes(t, std::nullopt, "");
  CHECK(t[0].path == "z");
  CHECK(t[1].path == "0bad");
}
