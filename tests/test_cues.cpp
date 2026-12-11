#include <doctest/doctest.h>

#include <cmath>

#include "core/nav/cues.hpp"
#include "core/nav/polyline.hpp"
#include "nav_fixtures.hpp"

using namespace hog;

namespace {

constexpr double kPi = 3.14159265358979323846;

// A course from legs of (heading in degrees, length in metres), a point every 10 m, with an
// optional sideways offset per point (for jitter).
std::vector<CoursePoint> legs(std::initializer_list<std::pair<double, double>> ls,
                              double (*jitter)(int) = nullptr) {
  const LocalFrame f(LatLon{45, 7});
  std::vector<CoursePoint> pts;
  double x = 0, y = 0;
  int i = 0;
  pts.push_back({f.to_latlon({x, y}), std::nullopt, 0});
  for (const auto& [heading, length] : ls) {
    const double h = heading * kPi / 180.0;
    for (int s = 0; s < static_cast<int>(length / 10); ++s, ++i) {
      x += 10 * std::sin(h);
      y += 10 * std::cos(h);
      const double j = jitter ? jitter(i) : 0;
      pts.push_back({f.to_latlon({x + j * std::cos(h), y - j * std::sin(h)}), std::nullopt, 0});
    }
  }
  Course c;
  c.pts = pts;
  finalize_course(c);
  return c.pts;
}

std::vector<Cue> turns(const std::vector<Cue>& cues) {
  std::vector<Cue> out;
  for (const auto& q : cues) {
    if (q.kind != CueKind::kFinish) out.push_back(q);
  }
  return out;
}

}  // namespace

TEST_CASE("cues: computed from the strava gpx match the file's cues") {
  auto c = parse_course(navfix::read("nav_route.gpx"), "x");
  REQUIRE(c.has_value());
  const auto cues = compute_cues(c->pts);
  const auto& want = navfix::route_cues();
  REQUIRE(cues.size() == want.size());
  for (std::size_t i = 0; i < want.size(); ++i) {
    CAPTURE(i);
    CHECK(cues[i].kind == want[i].kind);
    CHECK(std::abs(cues[i].dist_m - want[i].dist_m) < 15);
  }
}

TEST_CASE("cues: gentle curve under 35 degrees makes no cue") {
  // 30 degrees spread over 200 m in 3-degree steps.
  const auto pts = legs({{0, 200}, {3, 20}, {6, 20}, {9, 20}, {12, 20}, {15, 20}, {18, 20}, {21, 20},
                         {24, 20}, {27, 20}, {30, 20}, {30, 200}});
  CHECK(turns(compute_cues(pts)).empty());
}

TEST_CASE("cues: two right turns 20 m apart merge into one") {
  const auto pts = legs({{0, 300}, {90, 20}, {180, 300}});
  const auto t = turns(compute_cues(pts));
  REQUIRE(t.size() == 1);
  CHECK(t[0].kind == CueKind::kUTurn);
  CHECK(std::abs(t[0].dist_m - 310) < 15);
}

TEST_CASE("cues: classification by angle") {
  struct Case {
    double angle;
    CueKind kind;
  };
  const Case cases[] = {{45, CueKind::kSlightRight}, {90, CueKind::kRight},   {150, CueKind::kSharpRight},
                        {175, CueKind::kUTurn},      {-45, CueKind::kSlightLeft}, {-90, CueKind::kLeft},
                        {-150, CueKind::kSharpLeft}};
  for (const auto& k : cases) {
    CAPTURE(k.angle);
    const auto t = turns(compute_cues(legs({{0, 300}, {k.angle, 300}})));
    REQUIRE(t.size() == 1);
    CHECK(t[0].kind == k.kind);
    CHECK(std::abs(t[0].dist_m - 300) < 15);
  }
}

TEST_CASE("cues: gps jitter on a straight makes no cue") {
  const auto pts = legs({{0, 2000}}, [](int i) { return (i % 2 == 0) ? 3.0 : -3.0; });
  CHECK(turns(compute_cues(pts)).empty());
}

TEST_CASE("cues: finish cue at the end, also on a loop") {
  auto loop = parse_course(navfix::read("nav_loop.gpx"), "x");
  REQUIRE(loop.has_value());
  const auto cues = compute_cues(loop->pts);
  REQUIRE_FALSE(cues.empty());
  CHECK(cues.back().kind == CueKind::kFinish);
  CHECK(cues.back().dist_m == doctest::Approx(loop->length_m()));
  CHECK(turns(cues).size() == 3);  // the loop's last corner is the finish
}

TEST_CASE("cues: ensure_cues fills only when the file had none") {
  auto c = parse_course(navfix::read("nav_route.gpx"), "x");
  REQUIRE(c.has_value());
  ensure_cues(*c);
  CHECK(c->cues.size() == navfix::route_cues().size());
  CHECK_FALSE(c->cues_from_file);
  auto t = parse_course(navfix::read("nav_route_cues.tcx"), "x");
  REQUIRE(t.has_value());
  const auto notes = t->cues[0].note;
  ensure_cues(*t);
  CHECK(t->cues[0].note == notes);
}
