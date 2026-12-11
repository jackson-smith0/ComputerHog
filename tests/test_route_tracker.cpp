#include <doctest/doctest.h>

#include <cmath>

#include "core/io/gpx.hpp"
#include "core/nav/route_tracker.hpp"
#include "nav_fixtures.hpp"

using namespace hog;

namespace {

Course route(const char* name = "nav_route.gpx") {
  auto c = parse_course(navfix::read(name), "x");
  REQUIRE(c.has_value());
  return std::move(*c);
}

LatLon at_dist(const Course& c, double d) {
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

LatLon east_of(LatLon p, double m) {
  return {p.lat_deg, p.lon_deg + m / (kEarthRadiusM * std::cos(p.lat_deg * 3.14159265358979 / 180.0)) *
                                     180.0 / 3.14159265358979};
}

GnssFix fix(Millis t, LatLon p) {
  GnssFix f;
  f.t = t;
  f.valid = true;
  f.pos = p;
  f.hdop = 0.9f;
  f.sats = 12;
  f.speed_mps = 8.f;
  return f;
}

// Feeds a fix and a tick each second.
struct Rider {
  RouteTracker& tr;
  Millis t = 0;
  void go(LatLon p) {
    tr.on_fix(fix(t, p));
    tr.tick(t);
    t += 1000;
  }
  void along(const Course& c, double from, double to, double step = 8) {
    const double dir = to >= from ? 1 : -1;
    for (double d = from; dir * (to - d) >= 0; d += dir * step) go(at_dist(c, d));
  }
};

}  // namespace

TEST_CASE("tracker: progress along the route and remaining distance") {
  const Course c = route();
  RouteTracker tr{c};
  Rider r{tr};
  double last = -1;
  for (double d = 0; d <= 4000; d += 8) {
    r.go(at_dist(c, d));
    const auto& s = tr.state();
    CHECK(s.on_route_known);
    CHECK(std::abs(s.along_m - d) < 5);
    CHECK(s.along_m >= last - 5);
    CHECK(s.remaining_m == doctest::Approx(c.length_m() - s.along_m));
    CHECK(s.off_m < 2);
    CHECK_FALSE(s.off_course);
    last = s.along_m;
  }
}

TEST_CASE("tracker: next cue and distance to it") {
  const Course c = route();
  RouteTracker tr{c};
  Rider r{tr};
  r.along(c, 3900, 4150);
  const auto& s = tr.state();
  REQUIRE(s.next_cue != nullptr);
  CHECK(s.next_cue->kind == CueKind::kRight);
  CHECK(std::abs(s.to_next_cue_m - 250) < 10);
  REQUIRE(s.cue_after != nullptr);
  CHECK(s.cue_after->kind == CueKind::kLeft);
  // The cue stays next until 20 m past it.
  r.along(c, 4158, 4414);
  CHECK(tr.state().next_cue->kind == CueKind::kRight);
  r.along(c, 4422, 4430);
  CHECK(tr.state().next_cue->kind == CueKind::kLeft);
}

TEST_CASE("tracker: out-and-back spur does not jump to the return leg") {
  const Course c = route();
  RouteTracker tr{c};
  Rider r{tr};
  r.along(c, 13800, 14800);  // out along leg 5, u-turn, back along leg 6
  CHECK(std::abs(tr.state().along_m - 14800) < 10);
  RouteTracker tr2{c};
  Rider r2{tr2};
  r2.along(c, 13800, 14200);
  CHECK(std::abs(tr2.state().along_m - 14200) < 10);
}

TEST_CASE("tracker: loop start picks 0 and loop end reaches the finish") {
  const Course c = route("nav_loop.gpx");
  RouteTracker tr{c};
  Rider r{tr};
  r.go(at_dist(c, 0));
  CHECK(tr.state().along_m < 5);
  r.along(c, 8, c.length_m());
  CHECK(tr.state().along_m > c.length_m() - 10);
  CHECK(tr.state().finished);
  CHECK_FALSE(tr.state().wrong_way);
}

TEST_CASE("tracker: starting 400 m off the route") {
  const Course c = route();
  RouteTracker tr{c};
  Rider r{tr};
  const LatLon join = at_dist(c, 2000);
  for (int i = 0; i < 8; ++i) r.go(east_of(join, 400 - i * 8));
  const auto& s = tr.state();
  CHECK(s.off_course);
  CHECK(std::abs(s.off_m - 344) < 10);
  CHECK(std::abs(s.bearing_to_route_deg - 270) < 5);
  for (double m = 336; m >= 0; m -= 8) r.go(east_of(join, m));
  r.along(c, 2008, 2100);
  CHECK_FALSE(tr.state().off_course);
  CHECK(std::abs(tr.state().along_m - 2100) < 10);
}

TEST_CASE("tracker: off course raises after 5 s and clears within 30 m") {
  const Course c = route();
  RouteTracker tr{c};
  Rider r{tr};
  r.along(c, 1000, 1200);
  const LatLon p = at_dist(c, 1200);
  for (int i = 0; i < 10; ++i) r.go(east_of(p, 49));
  CHECK_FALSE(tr.state().off_course);
  for (int i = 0; i < 4; ++i) r.go(east_of(p, 55));
  CHECK_FALSE(tr.state().off_course);
  r.go(east_of(p, 55));
  r.go(east_of(p, 55));
  CHECK(tr.state().off_course);
  r.go(east_of(p, 35));
  CHECK(tr.state().off_course);
  r.go(east_of(p, 29));
  CHECK_FALSE(tr.state().off_course);
}

TEST_CASE("tracker: wrong way after 100 m backwards, clears on progress") {
  const Course c = route();
  RouteTracker tr{c};
  Rider r{tr};
  r.along(c, 1000, 1500);
  r.along(c, 1492, 1408);
  CHECK_FALSE(tr.state().wrong_way);
  r.along(c, 1400, 1384);  // 100 m back on two fixes: not yet
  CHECK_FALSE(tr.state().wrong_way);
  r.go(at_dist(c, 1376));  // the third in a row
  CHECK(tr.state().wrong_way);
  r.along(c, 1384, 1420);
  CHECK_FALSE(tr.state().wrong_way);
}

TEST_CASE("tracker: gps dropout freezes alerts") {
  const Course c = route();
  RouteTracker tr{c};
  Rider r{tr};
  r.along(c, 1000, 1200);
  r.go(east_of(at_dist(c, 1200), 80));  // one far fix, then nothing for 20 s
  for (int i = 0; i < 20; ++i) {
    tr.tick(r.t);
    r.t += 1000;
  }
  CHECK_FALSE(tr.state().off_course);
  CHECK_FALSE(tr.state().wrong_way);
  r.along(c, 1360, 1400);
  CHECK_FALSE(tr.state().off_course);
  CHECK(std::abs(tr.state().along_m - 1400) < 10);
}

TEST_CASE("tracker: single glitch fix 200 m away is ignored") {
  const Course c = route();
  RouteTracker tr{c};
  Rider r{tr};
  r.along(c, 1000, 1200);
  r.go(east_of(at_dist(c, 1208), 200));
  r.along(c, 1216, 1260);
  CHECK_FALSE(tr.state().off_course);
  CHECK(std::abs(tr.state().along_m - 1260) < 10);
}

TEST_CASE("tracker: invalid and poor fixes are ignored") {
  const Course c = route();
  RouteTracker tr{c};
  GnssFix f = fix(0, east_of(at_dist(c, 100), 500));
  f.valid = false;
  tr.on_fix(f);
  f.valid = true;
  f.hdop = 9.f;
  tr.on_fix(f);
  CHECK_FALSE(tr.state().on_route_known);
}

TEST_CASE("tracker: finished at the end") {
  const Course c = route();
  RouteTracker tr{c};
  Rider r{tr};
  r.along(c, 20500, c.length_m());
  CHECK(tr.state().finished);
  CHECK(tr.state().remaining_m < 10);
}

TEST_CASE("tracker: course without elevation has zero ascent remaining") {
  const Course c = route("nav_flat_noele.gpx");
  RouteTracker tr{c};
  Rider r{tr};
  r.along(c, 0, 500);
  CHECK(tr.state().ascent_remaining_m == 0);
  CHECK(tr.state().remaining_m == doctest::Approx(c.length_m() - tr.state().along_m));
}

TEST_CASE("tracker: ascent remaining falls over the climbs") {
  const Course c = route();
  RouteTracker tr{c};
  Rider r{tr};
  r.go(at_dist(c, 0));
  CHECK(std::abs(tr.state().ascent_remaining_m - navfix::kRouteAscent) < 4);
  r.along(c, 8, 2400);
  CHECK(std::abs(tr.state().ascent_remaining_m - 56) < 4);
}

TEST_CASE("tracker: heading from travel when the fix has none") {
  const Course c = route();
  RouteTracker tr{c};
  Rider r{tr};
  r.along(c, 100, 200);
  REQUIRE(tr.state().heading_deg.has_value());
  CHECK(std::abs(*tr.state().heading_deg - 0) < 3);  // leg 1 goes north
}

TEST_CASE("tracker: nav_ride replay raises off course once and wrong way once") {
  const Course c = route();
  RouteTracker tr{c};
  const auto pts = parse_gpx_track(navfix::read_text("nav_ride.gpx"));
  REQUIRE(pts.size() > 2000);
  int off = 0, wrong = 0;
  bool was_off = false, was_wrong = false;
  for (std::size_t i = 0; i < pts.size(); ++i) {
    const Millis t = static_cast<Millis>(i) * 1000;
    tr.on_fix(fix(t, pts[i].pos));
    tr.tick(t);
    const auto& s = tr.state();
    if (s.off_course && !was_off) ++off;
    if (s.wrong_way && !was_wrong) ++wrong;
    was_off = s.off_course;
    was_wrong = s.wrong_way;
  }
  CHECK(off == 1);
  CHECK(wrong == 1);
  CHECK_FALSE(was_off);
  CHECK_FALSE(was_wrong);
  CHECK(tr.state().finished);
}
