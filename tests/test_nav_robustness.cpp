// Navigation against hostile or unusual input: big files, bad coordinates, glitchy GPS.
#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "alloc_counter.hpp"
#include "core/nav/cues.hpp"
#include "core/nav/navigator.hpp"
#include "core/nav/route_tracker.hpp"

using namespace hog;

namespace {

constexpr double kPi = 3.14159265358979323846;
const LatLon kOrigin{45.5, -122.65};

// `east_m` and `north_m` from the origin.
LatLon off(double east_m, double north_m) {
  return {kOrigin.lat_deg + north_m / kEarthRadiusM * 180.0 / kPi,
          kOrigin.lon_deg + east_m / (kEarthRadiusM * std::cos(kOrigin.lat_deg * kPi / 180.0)) * 180.0 / kPi};
}

// A GPX route like a Strava export: time and elevation on every point unless `ele_every` says.
std::string gpx(const std::vector<LatLon>& pts, int ele_every = 1) {
  std::string s = "<?xml version=\"1.0\"?>\n<gpx version=\"1.1\" creator=\"x\" xmlns=\"http://www.topografix.com/GPX/1/1\">"
                  "<trk><name>Test</name><trkseg>\n";
  char buf[200];
  for (std::size_t i = 0; i < pts.size(); ++i) {
    std::snprintf(buf, sizeof buf, "<trkpt lat=\"%.7f\" lon=\"%.7f\">", pts[i].lat_deg, pts[i].lon_deg);
    s += buf;
    if (ele_every > 0 && i % static_cast<std::size_t>(ele_every) == 0) {
      std::snprintf(buf, sizeof buf, "<ele>%.1f</ele>", 100.0 + 20.0 * std::sin(static_cast<double>(i) / 500.0));
      s += buf;
    }
    s += "<time>2026-06-14T07:00:00Z</time></trkpt>\n";
  }
  s += "</trkseg></trk></gpx>\n";
  return s;
}

std::optional<Course> parse(const std::string& s) {
  return parse_course(std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(s.data()), s.size()), "x");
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

std::vector<LatLon> straight(int n, double step_m) {
  std::vector<LatLon> v;
  for (int i = 0; i < n; ++i) v.push_back(off(0, i * step_m));
  return v;
}

}  // namespace

TEST_CASE("robust: a 4 MB GPX route parses without a big memory peak") {
  std::vector<LatLon> v;
  for (int i = 0; i < 40000; ++i) v.push_back(off((i % 100) * 3.0, i * 1.5));
  const std::string s = gpx(v);
  REQUIRE(s.size() > 3'500'000);
  REQUIRE(s.size() < 4'194'304);
  alloc::reset_peak();
  const std::size_t base = alloc::live();
  const auto c = parse(s);
  const std::size_t peak = alloc::peak() - base;
  REQUIRE(c.has_value());
  CHECK(c->pts.size() > 35000);
  MESSAGE("peak while parsing: " << peak / 1024 << " KB for a " << s.size() / 1024 << " KB file");
  // The file itself is the caller's. Points take 32 bytes each here (24 on the device).
  CHECK(peak < 6u * 1024 * 1024);
}

TEST_CASE("robust: impossible coordinates are dropped from a route") {
  const auto v = straight(101, 10);
  for (const char* bad : {"<trkpt lat=\"nan\" lon=\"nan\"></trkpt>", "<trkpt lat=\"91\" lon=\"500\"></trkpt>",
                          "<trkpt lat=\"0\" lon=\"0\"></trkpt>", "<trkpt lat=\"inf\" lon=\"-inf\"></trkpt>"}) {
    CAPTURE(bad);
    std::string s = gpx(v);
    s.insert(s.find("<trkpt", s.find("<trkpt") + 2000), bad);
    const auto c = parse(s);
    REQUIRE(c.has_value());
    CHECK(c->length_m() == doctest::Approx(1000).epsilon(0.01));
  }
  std::string s = gpx(v);
  const auto at = s.find("<ele>", 3000);
  s.replace(at, s.find("</ele>", at) - at, "<ele>nan");
  const auto c = parse(s);
  REQUIRE(c.has_value());
  for (const auto& p : c->pts) {
    if (p.ele_m) CHECK(std::isfinite(*p.ele_m));
  }
}

TEST_CASE("robust: gaps in elevation are filled so climbs are found quickly") {
  std::vector<LatLon> v;
  for (int i = 0; i < 50000; ++i) v.push_back(off((i % 2) * 2.0, i * 4.0));  // 200 km
  auto c = parse(gpx(v, 0));
  REQUIRE(c.has_value());
  REQUIRE_FALSE(c->has_elevation);
  // Elevation only on the first point of a long route.
  std::string s = gpx(v, 0);
  s.replace(s.find("<time>"), 0, "<ele>100</ele>");
  c = parse(s);
  REQUIRE(c.has_value());
  CHECK(c->has_elevation);
  std::size_t missing = 0;
  for (const auto& p : c->pts) missing += p.ele_m ? 0 : 1;
  CHECK(missing == 0);
  const auto t0 = std::chrono::steady_clock::now();
  const Navigator nav(std::move(*c));
  const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
  MESSAGE("navigator setup took " << ms << " ms");
  CHECK(ms < 1500);
}

TEST_CASE("robust: one glitch fix onto the other leg of a hairpin is not wrong way") {
  // North 1000 m, 60 m east, then south 1000 m: legs 60 m apart.
  std::vector<LatLon> v;
  for (int i = 0; i <= 100; ++i) v.push_back(off(0, i * 10));
  for (int i = 0; i <= 100; ++i) v.push_back(off(60, 1000 - i * 10));
  auto c = parse(gpx(v));
  REQUIRE(c.has_value());
  RouteTracker tr(std::move(*c));
  Millis t = 0;
  for (int i = 0; i <= 40; ++i, t += 1000) {
    tr.on_fix(fix(t, off(60, 1000 - i * 10)));
    tr.tick(t);
  }
  const double before = tr.state().along_m;
  CHECK(before > 1400);
  tr.on_fix(fix(t, off(2, 600)));  // one bad fix 58 m west, onto the outbound leg
  tr.tick(t);
  CHECK_FALSE(tr.state().wrong_way);
  CHECK(tr.state().along_m >= before - 20);  // the route position did not jump back 860 m
  t += 1000;
  for (int i = 41; i <= 50; ++i, t += 1000) {
    tr.on_fix(fix(t, off(60, 1000 - i * 10)));
    tr.tick(t);
    CHECK_FALSE(tr.state().wrong_way);
  }
  CHECK(tr.state().along_m > 1500);
}

TEST_CASE("robust: really riding back along the route still raises wrong way") {
  auto c = parse(gpx(straight(301, 10)));
  REQUIRE(c.has_value());
  RouteTracker tr(std::move(*c));
  Millis t = 0;
  for (int d = 0; d <= 2000; d += 8, t += 1000) {
    tr.on_fix(fix(t, off(0, d)));
    tr.tick(t);
  }
  bool raised = false;
  for (int d = 2000; d >= 1700; d -= 8, t += 1000) {
    tr.on_fix(fix(t, off(0, d)));
    tr.tick(t);
    raised = raised || tr.state().wrong_way;
  }
  CHECK(raised);
}

TEST_CASE("robust: off course tracking does not allocate on every fix") {
  std::vector<LatLon> v;
  for (int i = 0; i < 20000; ++i) v.push_back(off((i % 2) * 2.0, i * 5.0));
  auto c = parse(gpx(v));
  REQUIRE(c.has_value());
  RouteTracker tr(std::move(*c));
  Millis t = 0;
  for (int i = 0; i < 10; ++i, t += 1000) {
    tr.on_fix(fix(t, off(400, i * 8.0)));  // a car park 400 m off the route
    tr.tick(t);
  }
  REQUIRE(tr.state().off_course);
  const std::size_t before = alloc::count();
  for (int i = 10; i < 40; ++i, t += 1000) {
    tr.on_fix(fix(t, off(400, i * 8.0)));
    tr.tick(t);
  }
  CHECK(alloc::count() == before);
  CHECK(tr.state().off_course);
  CHECK(tr.state().off_m == doctest::Approx(400).epsilon(0.02));
  // Riding over to the route picks it up where the rider joins it.
  for (int e = 400; e >= 0; e -= 8, t += 1000) {
    tr.on_fix(fix(t, off(e, 320)));
    tr.tick(t);
  }
  for (int i = 0; i < 6; ++i, t += 1000) {
    tr.on_fix(fix(t, off(0, 320 + i * 8.0)));
    tr.tick(t);
  }
  CHECK_FALSE(tr.state().off_course);
  CHECK(tr.state().along_m == doctest::Approx(360).epsilon(0.1));
}

namespace {
// North 2000 m and straight back along the same road: every point but the turnaround is passed
// twice, and both passes are equally close.
Course out_and_back() {
  std::vector<LatLon> v;
  for (int i = 0; i <= 200; ++i) v.push_back(off(0, i * 10));
  for (int i = 1; i <= 200; ++i) v.push_back(off(0, 2000 - i * 10));
  auto c = parse(gpx(v));
  REQUIRE(c.has_value());
  return std::move(*c);
}

// Where a rider `along_m` into out_and_back() is, and the way they face.
LatLon oab_pos(double along_m) { return off(0, along_m <= 2000 ? along_m : 4000 - along_m); }
float oab_course(double along_m) { return along_m < 2000 ? 0.f : 180.f; }

struct OabRide {
  RouteTracker& tr;
  bool with_course;
  Millis t = 0;
  int wrong_way_fixes = 0;
  void go(double along_m) {
    GnssFix f = fix(t, oab_pos(along_m));
    if (with_course) f.course_deg = oab_course(along_m);
    tr.on_fix(f);
    tr.tick(t);
    if (tr.state().wrong_way) ++wrong_way_fixes;
    t += 1000;
  }
  void ride(double from, double to) {
    for (double d = from; d <= to; d += 8) go(d);
  }
};
}  // namespace

TEST_CASE("robust: a GPS dropout at the turnaround of an out-and-back keeps the right leg") {
  for (const bool with_course : {true, false}) {
    CAPTURE(with_course);
    RouteTracker tr(out_and_back());
    OabRide r{tr, with_course};
    r.ride(0, 1850);  // 150 m before the turnaround
    r.t += 25000;     // no fix for 25 s: round the turnaround and 50 m back
    r.ride(2050, 3990);
    CHECK(r.wrong_way_fixes == 0);
    CHECK(tr.state().along_m == doctest::Approx(3990).epsilon(0.003));
    CHECK(tr.state().finished);
  }
}

TEST_CASE("robust: navigation started on the return leg of an out-and-back") {
  {
    // With the receiver's course the first fix already takes the return leg.
    RouteTracker tr(out_and_back());
    OabRide r{tr, true};
    r.go(2500);
    CHECK(tr.state().along_m == doctest::Approx(2500).epsilon(0.004));
    r.ride(2508, 3990);
    CHECK(r.wrong_way_fixes == 0);
    CHECK(tr.state().finished);
  }
  {
    // Without it, the heading from the first 10 m of travel moves it to the return leg.
    RouteTracker tr(out_and_back());
    OabRide r{tr, false};
    r.ride(2500, 3990);
    CHECK(r.wrong_way_fixes == 0);
    CHECK(tr.state().along_m == doctest::Approx(3990).epsilon(0.003));
    CHECK(tr.state().finished);
  }
}

namespace {
struct Wpt {
  LatLon pos;
  const char* type;
  const char* name;
};
// gpx() with waypoints, in the given order, before the track.
std::string gpx_with_wpts(const std::vector<LatLon>& pts, const std::vector<Wpt>& wpts) {
  std::string s = gpx(pts);
  std::string w;
  char buf[300];
  for (const Wpt& p : wpts) {
    std::snprintf(buf, sizeof buf, "<wpt lat=\"%.7f\" lon=\"%.7f\"><name>%s</name><type>%s</type></wpt>\n",
                  p.pos.lat_deg, p.pos.lon_deg, p.name, p.type);
    w += buf;
  }
  s.insert(s.find("<trk>"), w);
  return s;
}

// North 1000 m, a right turn, east 1000 m.
std::vector<LatLon> corner_route() {
  std::vector<LatLon> v;
  for (int i = 0; i <= 100; ++i) v.push_back(off(0, i * 10));
  for (int i = 1; i <= 100; ++i) v.push_back(off(i * 10, 1000));
  return v;
}

std::vector<Cue> cues_of(Course c) {
  ensure_cues(c);
  return c.cues;
}
}  // namespace

TEST_CASE("robust: a GPX waypoint for water does not turn off computed turns") {
  auto c = parse(gpx_with_wpts(corner_route(), {{off(0, 400), "Water", "Fountain"}}));
  REQUIRE(c.has_value());
  CHECK_FALSE(c->cues_from_file);
  const auto cues = cues_of(*c);
  const auto has = [&](CueKind k, double at) {
    return std::any_of(cues.begin(), cues.end(),
                       [&](const Cue& q) { return q.kind == k && std::abs(q.dist_m - at) < 15; });
  };
  CHECK(has(CueKind::kWater, 400));
  CHECK(has(CueKind::kRight, 1000));
  CHECK(has(CueKind::kFinish, 2000));
  CHECK(std::is_sorted(cues.begin(), cues.end(), [](const Cue& a, const Cue& b) { return a.dist_m < b.dist_m; }));
  // ensure_cues twice adds nothing more.
  Course twice = *c;
  ensure_cues(twice);
  ensure_cues(twice);
  CHECK(twice.cues.size() == cues.size());
}

TEST_CASE("robust: GPX waypoints out of route order are all kept") {
  auto c = parse(gpx_with_wpts(corner_route(), {{off(0, 990), "Right", "Turn right"},
                                                {off(500, 1000), "Water", "Fountain"},
                                                {off(0, 300), "Food", "Cafe"},
                                                {off(800, 1000), "Summit", "Top"}}));
  REQUIRE(c.has_value());
  REQUIRE(c->cues.size() == 5);  // and the finish
  CHECK(c->cues[0].kind == CueKind::kFood);
  CHECK(c->cues[0].dist_m == doctest::Approx(300).epsilon(0.02));
  CHECK(c->cues[1].kind == CueKind::kRight);
  CHECK(c->cues[2].kind == CueKind::kWater);
  CHECK(c->cues[3].kind == CueKind::kSummit);
  CHECK(c->cues[4].kind == CueKind::kFinish);
}

TEST_CASE("robust: file cues on an out-and-back land on the leg they belong to") {
  // Out north on one side of the road and back 6 m east. The outbound cues sit 4 m east of the
  // outbound line, nearer the return leg.
  std::vector<LatLon> v;
  for (int i = 0; i <= 200; ++i) v.push_back(off(0, i * 10));
  for (int i = 0; i <= 200; ++i) v.push_back(off(6, 2000 - i * 10));
  auto c = parse(gpx_with_wpts(v, {{off(4, 500), "Left", "Left at the church"},
                                   {off(4, 1500), "Right", "Right at the bridge"},
                                   {off(3, 2000), "U-Turn", "Turn around"},
                                   {off(4, 1000), "Left", "Left at the school"}}));
  REQUIRE(c.has_value());
  REQUIRE(c->cues.size() == 5);
  CHECK(c->cues[0].dist_m == doctest::Approx(500).epsilon(0.01));
  CHECK(c->cues[1].dist_m == doctest::Approx(1500).epsilon(0.01));
  CHECK(c->cues[2].kind == CueKind::kUTurn);
  CHECK(c->cues[3].dist_m == doctest::Approx(3006).epsilon(0.01));
  CHECK(c->cues[3].note == "Left at the school");
}

TEST_CASE("robust: a turn after a winding stretch is cued where it is") {
  // North 500 m, then 300 m of bends 40 degrees each way every 35 m, 30 m on, then a left.
  std::vector<LatLon> v;
  double x = 0, y = 0, heading = 0;
  const auto walk = [&](double len) {
    for (double d = 0; d < len; d += 5) {
      x += 5 * std::sin(heading * kPi / 180);
      y += 5 * std::cos(heading * kPi / 180);
      v.push_back(off(x, y));
    }
  };
  v.push_back(off(0, 0));
  walk(500);
  double along = 500;
  for (int k = 0; k < 9; ++k) {
    heading += k % 2 ? -40 : 40;
    walk(35);
    along += 35;
  }
  heading = 0;  // north again
  walk(30);
  along += 30;
  const double left_at = along;
  heading = -90;  // a left onto a road going west
  walk(500);
  auto c = parse(gpx(v));
  REQUIRE(c.has_value());
  const auto cues = cues_of(*c);
  const bool found = std::any_of(cues.begin(), cues.end(), [&](const Cue& q) {
    return (q.kind == CueKind::kLeft || q.kind == CueKind::kSharpLeft) && std::abs(q.dist_m - left_at) < 45;
  });
  CHECK(found);
}

TEST_CASE("robust: joining a loop 200 m before its start does not finish it") {
  // A 4 km square loop; the rider joins 200 m before the start and rides on round.
  std::vector<LatLon> v;
  for (int i = 0; i <= 100; ++i) v.push_back(off(0, i * 10));
  for (int i = 1; i <= 100; ++i) v.push_back(off(i * 10, 1000));
  for (int i = 1; i <= 100; ++i) v.push_back(off(1000, 1000 - i * 10));
  for (int i = 1; i <= 100; ++i) v.push_back(off(1000 - i * 10, 0));
  auto c = parse(gpx(v));
  REQUIRE(c.has_value());
  RouteTracker tr(std::move(*c));
  Millis t = 0;
  for (int e = 200; e >= 0; e -= 8, t += 1000) {
    tr.on_fix(fix(t, off(e, 0)));
    tr.tick(t);
  }
  CHECK_FALSE(tr.state().finished);
  // Then round the whole loop: no wrong way at the start, finished at the end.
  bool wrong = false;
  const auto ride = [&](double x0, double y0, double x1, double y1) {
    const double len = std::hypot(x1 - x0, y1 - y0);
    for (double d = 8; d <= len; d += 8, t += 1000) {
      tr.on_fix(fix(t, off(x0 + (x1 - x0) * d / len, y0 + (y1 - y0) * d / len)));
      tr.tick(t);
      wrong = wrong || tr.state().wrong_way;
      CHECK((!tr.state().finished || (x1 == 0 && y1 == 0)));
    }
  };
  ride(0, 0, 0, 1000);
  ride(0, 1000, 1000, 1000);
  ride(1000, 1000, 1000, 0);
  ride(1000, 0, 0, 0);
  CHECK_FALSE(wrong);
  CHECK(tr.state().finished);
}

TEST_CASE("robust: XML nested past 64 levels is refused, not followed") {
  std::string s = "<?xml version=\"1.0\"?><gpx>";
  for (int i = 0; i < 100000; ++i) s += "<a>";
  for (int i = 0; i < 100000; ++i) s += "</a>";
  s += "</gpx>";
  alloc::reset_peak();
  const std::size_t base = alloc::live();
  CHECK_FALSE(parse(s).has_value());
  CHECK(alloc::peak() - base < 64u * 1024);

  // 60 levels is still read (a GPX extension can nest a few).
  std::string ok = gpx(straight(3, 10));
  std::string deep;
  for (int i = 0; i < 55; ++i) deep += "<x>";
  for (int i = 0; i < 55; ++i) deep += "</x>";
  ok.insert(ok.find("<trk>"), "<extensions>" + deep + "</extensions>");
  CHECK(parse(ok).has_value());
}

TEST_CASE("robust: a file full of the point tag name does not reserve memory for it") {
  // 6 MB of "trkpt" in a comment, and a three-point track.
  std::string s = gpx(straight(3, 10));
  std::string junk = "<!--";
  for (int i = 0; i < 1'000'000; ++i) junk += "trkpt ";
  junk += "-->";
  s.insert(s.find("<trk>"), junk);
  alloc::reset_peak();
  const std::size_t base = alloc::live();
  const auto c = parse(s);
  REQUIRE(c.has_value());
  CHECK(c->pts.size() == 3);
  CHECK(alloc::peak() - base < 1024u * 1024);
}
