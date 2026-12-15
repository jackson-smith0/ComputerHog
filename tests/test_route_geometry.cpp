#include <doctest/doctest.h>

#include <cmath>

#include "core/nav/route_geometry.hpp"
#include "core/util/geo.hpp"

using namespace hog;

namespace {

constexpr double kPi = 3.14159265358979;
const LatLon kStart{45.0, 7.0};

// A straight route from kStart, `length_m` long, heading `bearing_deg`, one point every `step_m`.
Course straight(double bearing_deg, double length_m, double step_m = 10, bool ele = true) {
  Course c;
  c.name = "straight";
  const double b = bearing_deg * kPi / 180.0;
  for (double d = 0; d <= length_m + 1e-6; d += step_m) {
    CoursePoint p;
    const double n = d * std::cos(b);
    const double e = d * std::sin(b);
    p.pos = {kStart.lat_deg + n / kEarthRadiusM * 180.0 / kPi,
             kStart.lon_deg + e / (kEarthRadiusM * std::cos(kStart.lat_deg * kPi / 180.0)) * 180.0 / kPi};
    if (ele) p.ele_m = static_cast<float>(100 + d * 0.05);  // 5% all the way
    c.pts.push_back(p);
  }
  finalize_course(c);
  return c;
}

LatLon along(const Course& c, double d) {
  for (std::size_t i = 1; i < c.pts.size(); ++i) {
    if (c.pts[i].dist_m >= d) {
      const double seg = c.pts[i].dist_m - c.pts[i - 1].dist_m;
      const double t = seg > 0 ? (d - c.pts[i - 1].dist_m) / seg : 0;
      return {c.pts[i - 1].pos.lat_deg + (c.pts[i].pos.lat_deg - c.pts[i - 1].pos.lat_deg) * t,
              c.pts[i - 1].pos.lon_deg + (c.pts[i].pos.lon_deg - c.pts[i - 1].pos.lon_deg) * t};
    }
  }
  return c.pts.back().pos;
}

constexpr int kW = 240;
constexpr int kH = 200;

}  // namespace

TEST_CASE("geometry: rider at lower third, heading up") {
  const Course c = straight(0, 2000);
  const MapGeometry g = map_geometry(c, along(c, 1000), 0, 1000, 300, kW, kH);
  REQUIRE(g.ahead.size() > 5);
  REQUIRE(g.ridden.size() > 5);
  CHECK(g.ahead.front().x == kW / 2);
  CHECK(std::abs(g.ahead.front().y - 3 * kH / 4) <= 1);
  for (const ScreenPoint& p : g.ahead) {
    CHECK(std::abs(p.x - kW / 2) <= 1);
    CHECK(p.y <= 3 * kH / 4);
  }
  for (const ScreenPoint& p : g.ridden) CHECK(p.y >= 3 * kH / 4 - 1);
  // 300 m ahead over 150 px: 100 m ahead is 50 px up, and the line reaches the top.
  CHECK(g.ahead.back().y < 0);
}

TEST_CASE("geometry: heading east rotates the route") {
  const Course c = straight(90, 2000);
  const MapGeometry g = map_geometry(c, along(c, 500), 90, 500, 300, kW, kH);
  REQUIRE(g.ahead.size() > 5);
  for (const ScreenPoint& p : g.ahead) CHECK(std::abs(p.x - kW / 2) <= 1);
  CHECK(g.ahead.back().y < g.ahead.front().y - 50);
  // Facing north instead, the same route runs off to the right.
  const MapGeometry n = map_geometry(c, along(c, 500), 0, 500, 300, kW, kH);
  CHECK(n.ahead.back().x > kW);
  CHECK(std::abs(n.ahead.back().y - 3 * kH / 4) <= 1);
}

TEST_CASE("geometry: points outside the span are dropped and parts capped at 400") {
  const Course c = straight(0, 6000);
  const MapGeometry g = map_geometry(c, along(c, 3000), 0, 3000, 300, kW, kH);
  // Everything but the last point (which reaches the edge) is on screen, with a 20 px margin.
  for (std::size_t i = 0; i + 1 < g.ahead.size(); ++i) CHECK(g.ahead[i].y >= -20);
  for (std::size_t i = 0; i + 1 < g.ridden.size(); ++i) CHECK(g.ridden[i].y <= kH + 20);
  CHECK(g.ahead.size() < 40);

  const Course dense = straight(0, 6000, 1);
  const MapGeometry d = map_geometry(dense, along(dense, 3000), 0, 3000, 2000, kW, kH);
  CHECK(d.ahead.size() <= 400);
  CHECK(d.ridden.size() <= 400);
  CHECK(d.ahead.back().y < 0);  // still reaches the top edge after thinning
}

TEST_CASE("geometry: next cue position") {
  Course c = straight(0, 2000);
  c.cues.push_back({1100, CueKind::kRight, ""});
  const MapGeometry g = map_geometry(c, along(c, 1000), 0, 1000, 300, kW, kH);
  REQUIRE(g.next_cue.has_value());
  CHECK(std::abs(g.next_cue->x - kW / 2) <= 1);
  CHECK(std::abs(g.next_cue->y - (3 * kH / 4 - 50)) <= 2);
  // A cue already passed is not shown.
  const MapGeometry later = map_geometry(c, along(c, 1200), 0, 1200, 300, kW, kH);
  CHECK_FALSE(later.next_cue.has_value());
}

TEST_CASE("geometry: span is 300 m near a turn, up to 2 km when fast") {
  CHECK(choose_map_span(250.0, 12.0f) == 300);
  CHECK(choose_map_span(std::nullopt, std::nullopt) == 300);
  CHECK(choose_map_span(std::nullopt, 2.0f) == 300);
  CHECK(choose_map_span(5000.0, 10.0f) == doctest::Approx(600));
  CHECK(choose_map_span(5000.0, 50.0f) == 2000);
  CHECK(choose_map_span(5000.0, 8.0f) == 500);    // 480 m: the nearest step
  CHECK(choose_map_span(5000.0, 12.5f) == 800);   // 750 m
  CHECK(choose_map_span(5000.0, 19.0f) == 1250);  // 1140 m
}

TEST_CASE("geometry: profile sampling and no-elevation empty") {
  const Course c = straight(0, 2000);
  const std::vector<float> p = sample_profile(c, 0, 2000, 5);
  REQUIRE(p.size() == 5);
  CHECK(p[0] == doctest::Approx(100).epsilon(0.01));
  CHECK(p[2] == doctest::Approx(150).epsilon(0.01));
  CHECK(p[4] == doctest::Approx(200).epsilon(0.01));
  CHECK(sample_profile(straight(0, 2000, 10, false), 0, 2000, 5).empty());
  CHECK(sample_profile(c, 0, 2000, 0).empty());
}
