// Navigation against hostile or unusual input: big files, bad coordinates, glitchy GPS.
#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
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

namespace {
// A route through `corners` (east, north in metres) with a point every 10 m.
std::vector<LatLon> through(const std::vector<std::pair<double, double>>& corners) {
  std::vector<LatLon> v{off(corners[0].first, corners[0].second)};
  for (std::size_t k = 1; k < corners.size(); ++k) {
    const auto [x0, y0] = corners[k - 1];
    const auto [x1, y1] = corners[k];
    const int n = std::max(1, static_cast<int>(std::lround(std::hypot(x1 - x0, y1 - y0) / 10)));
    for (int i = 1; i <= n; ++i) v.push_back(off(x0 + (x1 - x0) * i / n, y0 + (y1 - y0) * i / n));
  }
  return v;
}

// Deterministic noise: a small LCG and Box-Muller.
struct Noise {
  std::uint32_t s;
  double uniform() {
    s = s * 1664525u + 1013904223u;
    return ((s >> 8) + 0.5) / 16777216.0;
  }
  double gauss() { return std::sqrt(-2 * std::log(uniform())) * std::cos(2 * kPi * uniform()); }
};

struct RideResult {
  double worst_along_error = 0;
  int wrong_way_fixes = 0;
  bool finished_early = false;
  bool finished = false;
};

// Rides `corners` from start to end at `speed` m/s, one fix a second, with gaussian noise of
// `pos_sigma` metres on the position and `course_sigma` degrees on the receiver's course (no
// course at all when `course_sigma` is negative).
RideResult ride_route(const std::vector<std::pair<double, double>>& corners, double speed, double pos_sigma,
                      double course_sigma, std::uint32_t seed) {
  auto c = parse(gpx(through(corners)));
  REQUIRE(c.has_value());
  const double length = c->length_m();
  RouteTracker tr(std::move(*c));
  Noise n{seed};
  RideResult r;
  std::vector<double> at{0};  // distance along the corners to each corner
  for (std::size_t k = 1; k < corners.size(); ++k)
    at.push_back(at.back() + std::hypot(corners[k].first - corners[k - 1].first, corners[k].second - corners[k - 1].second));
  Millis t = 0;
  for (double along = 0; along <= at.back(); along += speed, t += 1000) {
    std::size_t k = 1;
    while (k + 1 < corners.size() && along > at[k]) ++k;
    const auto [x0, y0] = corners[k - 1];
    const auto [x1, y1] = corners[k];
    const double u = (along - at[k - 1]) / (at[k] - at[k - 1]);
    GnssFix f = fix(t, off(x0 + (x1 - x0) * u + pos_sigma * n.gauss(), y0 + (y1 - y0) * u + pos_sigma * n.gauss()));
    f.speed_mps = static_cast<float>(speed);
    if (course_sigma >= 0) {
      const double b = std::atan2(x1 - x0, y1 - y0) * 180 / kPi + course_sigma * n.gauss();
      f.course_deg = static_cast<float>(std::fmod(b + 720, 360));
    }
    tr.on_fix(f);
    tr.tick(t);
    r.worst_along_error = std::max(r.worst_along_error, std::abs(tr.state().along_m - along));
    if (tr.state().wrong_way) ++r.wrong_way_fixes;
    if (tr.state().finished && along < 0.9 * length) r.finished_early = true;
  }
  r.finished = tr.state().finished;
  return r;
}

const std::vector<std::pair<double, double>> kSquareLoop{{0, 0}, {0, 1000}, {1000, 1000}, {1000, 0}, {0, 0}};
const std::vector<std::pair<double, double>> kOutAndBack{{0, 0}, {0, 2000}, {0, 0}};
// Five 300 m legs 20 m apart, joined by hairpins.
const std::vector<std::pair<double, double>> kSwitchbacks{{0, 0}, {300, 0}, {300, 20}, {0, 20}, {0, 40}, {300, 40},
                                                          {300, 60}, {0, 60}, {0, 80}, {300, 80}};
// 1 km stick north, a 3 km loop clockwise, back down the stick.
const std::vector<std::pair<double, double>> kLollipop{{0, 0}, {0, 1000}, {-375, 1000}, {-375, 1750},
                                                       {375, 1750}, {375, 1000}, {0, 1000}, {0, 0}};
// A figure 8 crossing itself at (0, 500).
const std::vector<std::pair<double, double>> kFigure8{{0, 0}, {0, 1000}, {500, 1000}, {500, 500}, {-500, 500},
                                                      {-500, 0}, {0, 0}};
}  // namespace

TEST_CASE("robust: noisy riding on routes that pass places twice stays on the right pass") {
  const struct {
    const char* name;
    const std::vector<std::pair<double, double>>* corners;
  } routes[] = {{"out-and-back", &kOutAndBack}, {"switchbacks", &kSwitchbacks}, {"lollipop", &kLollipop},
                {"figure 8", &kFigure8}, {"square loop", &kSquareLoop}};
  for (const auto& route : routes) {
    for (const double course_sigma : {0.0, 10.0, 25.0, -1.0}) {
      int off_by_40 = 0, wrong_way = 0, early = 0, unfinished = 0;
      double worst = 0;
      for (std::uint32_t seed = 1; seed <= 20; ++seed) {
        const RideResult r = ride_route(*route.corners, 6, 3, course_sigma, seed);
        worst = std::max(worst, r.worst_along_error);
        off_by_40 += r.worst_along_error > 40;
        wrong_way += r.wrong_way_fixes > 0;
        early += r.finished_early;
        unfinished += !r.finished;
      }
      const std::string name = route.name;
      CAPTURE(name);
      CAPTURE(course_sigma);  // negative: no course from the receiver, heading from travel
      CAPTURE(worst);
      CHECK(off_by_40 == 0);
      CHECK(wrong_way == 0);
      CHECK(early == 0);
      CHECK(unfinished == 0);
    }
  }
}

TEST_CASE("robust: one fix facing backwards near the start does not finish the route") {
  for (const auto* corners : {&kSquareLoop, &kOutAndBack}) {
    for (const float course : {180.f, 225.f, 135.f}) {
      CAPTURE(course);
      auto c = parse(gpx(through(*corners)));
      REQUIRE(c.has_value());
      RouteTracker tr(std::move(*c));
      Millis t = 0;
      const auto go = [&](double north, float deg, float speed) {
        GnssFix f = fix(t, off(0, north));
        f.course_deg = deg;
        f.speed_mps = speed;
        tr.on_fix(f);
        tr.tick(t);
        t += 1000;
      };
      go(0, 0, 3);
      go(3, 0, 3);
      go(4, course, 2);  // one bad course 4 m from the start
      for (int i = 0; i < 20; ++i) go(6 + 3 * i, 0, 3);
      CHECK_FALSE(tr.state().finished);
      CHECK(tr.state().along_m == doctest::Approx(63).epsilon(0.2));
      CHECK_FALSE(tr.state().wrong_way);
    }
  }
}

TEST_CASE("robust: circling in a car park at the start does not finish the route") {
  for (const auto* corners : {&kSquareLoop, &kOutAndBack}) {
    auto c = parse(gpx(through(*corners)));
    REQUIRE(c.has_value());
    RouteTracker tr(std::move(*c));
    Millis t = 0;
    for (int i = 0; i < 120; ++i, t += 1000) {  // 15 m circles at 3 m/s, centred 5 m east of the start
      const double a = i * 3.0 / 15.0;
      GnssFix f = fix(t, off(5 + 15 * std::cos(a), 15 * std::sin(a)));
      f.speed_mps = 3;
      f.course_deg = static_cast<float>(std::fmod(360 + 360 - a * 180 / kPi, 360));
      tr.on_fix(f);
      tr.tick(t);
      CHECK_FALSE(tr.state().finished);
    }
  }
}

TEST_CASE("robust: turning round on an out-and-back raises wrong way") {
  for (const bool with_course : {true, false}) {
    CAPTURE(with_course);
    RouteTracker tr(out_and_back());
    OabRide r{tr, with_course};
    r.ride(0, 1000);
    for (double d = 1000; d >= 400; d -= 8) {  // turned round at 1000 m, rides back 600 m
      GnssFix f = fix(r.t, oab_pos(d));
      if (with_course) f.course_deg = 180.f;
      tr.on_fix(f);
      tr.tick(r.t);
      if (tr.state().wrong_way) ++r.wrong_way_fixes;
      r.t += 1000;
      CHECK(tr.state().along_m < 1010);
    }
    CHECK(r.wrong_way_fixes > 40);
  }
}

TEST_CASE("robust: a loop joined late finishes after one lap") {
  auto c = parse(gpx(through(kSquareLoop)));
  REQUIRE(c.has_value());
  RouteTracker tr(std::move(*c));
  Millis t = 0;
  // Joined 3200 m in, 800 m before the start, then round: 3200 -> 4000 -> 0 -> 3200.
  const auto pos = [](double a) {
    a = std::fmod(a, 4000);
    if (a < 1000) return off(0, a);
    if (a < 2000) return off(a - 1000, 1000);
    if (a < 3000) return off(1000, 3000 - a);
    return off(4000 - a, 0);
  };
  double done = 0;
  for (; done <= 4300; done += 8, t += 1000) {
    tr.on_fix(fix(t, pos(3200 + done)));
    tr.tick(t);
    if (tr.state().finished) break;
  }
  CHECK(tr.state().finished);
  CHECK(done >= 3900);
  CHECK(done <= 4150);
}

TEST_CASE("robust: a road that zigzags about a straight line has no turn cues") {
  // 600 m north with the road weaving 21 degrees either side every 25 m, then a real right.
  for (const int kLeg : {12, 18, 25, 35}) {  // bends closer than the 40 m merge distance
  CAPTURE(kLeg);
  std::vector<std::pair<double, double>> corners{{0, 0}, {0, 100}};
  double x = 0, y = 100;
  for (int i = 0; i < 600 / kLeg; ++i) {
    x += (i % 2 ? -1 : 1) * kLeg * std::sin(21 * kPi / 180);
    y += kLeg * std::cos(21 * kPi / 180);
    corners.push_back({x, y});
  }
  corners.push_back({x, y + 200});
  corners.push_back({x + 400, y + 200});
  auto c = parse(gpx(through(corners)));
  REQUIRE(c.has_value());
  const auto cues = cues_of(*c);
  int turns = 0;
  for (const Cue& q : cues) {
    if (!is_turn(q.kind)) continue;
    ++turns;
    CHECK(q.kind == CueKind::kRight);
    CHECK(q.dist_m == doctest::Approx(c->length_m() - 400).epsilon(0.03));
  }
  CHECK(turns == 1);
  }
}

namespace {
// A rider on a straight north-south road: `north_m` from the origin.
struct Rider {
  RouteTracker tr;
  Noise n{1};
  Millis t = 0;
  int wrong_way_fixes = 0;
  bool finished_at_wrong_place = false;
  double finish_from_m = 0;  // finished only counts from this far along
  void at(double east, double north, double speed, std::optional<float> course, double sigma = 0) {
    GnssFix f = fix(t, off(east + sigma * n.gauss(), north + sigma * n.gauss()));
    f.speed_mps = static_cast<float>(speed);
    f.course_deg = course;
    tr.on_fix(f);
    tr.tick(t);
    if (tr.state().wrong_way) ++wrong_way_fixes;
    if (tr.state().finished && tr.state().along_m < finish_from_m) finished_at_wrong_place = true;
    t += 1000;
  }
  void gap(int s) { t += s * 1000; }
};

Course course_through(const std::vector<std::pair<double, double>>& corners) {
  auto c = parse(gpx(through(corners)));
  REQUIRE(c.has_value());
  return std::move(*c);
}
}  // namespace

TEST_CASE("robust: a long wait at the start of a loop does not count as riding it") {
  for (const double sigma : {1.0, 1.5, 3.0}) {
    CAPTURE(sigma);
    Rider r{RouteTracker(course_through(kSquareLoop))};
    r.finish_from_m = 3900;
    for (int i = 0; i < 1800; ++i) r.at(0, 20, 0.2, std::nullopt, sigma);  // 30 min standing
    for (double a = 20; a <= 4000; a += 6) {
      if (a < 1000) r.at(0, a, 6, 0.f);
      else if (a < 2000) r.at(a - 1000, 1000, 6, 90.f);
      else if (a < 3000) r.at(1000, 3000 - a, 6, 180.f);
      else r.at(4000 - a, 0, 6, 270.f);
    }
    CHECK_FALSE(r.finished_at_wrong_place);
    CHECK(r.tr.state().finished);
  }
}

TEST_CASE("robust: a long stop at the turnaround of an out-and-back does not finish it early") {
  Rider r{RouteTracker(course_through({{0, 0}, {0, 3000}, {0, 0}}))};
  r.finish_from_m = 5900;
  for (double a = 0; a < 3000; a += 6) r.at(0, a, 6, 0.f);
  for (int i = 0; i < 2700; ++i) r.at(0, 3000, 0.2, std::nullopt, 1.5);  // 45 min lunch
  for (double a = 3000; a <= 6000; a += 6) r.at(0, 6000 - a, 6, 180.f);
  CHECK_FALSE(r.finished_at_wrong_place);
  CHECK(r.tr.state().finished);
  CHECK(r.wrong_way_fixes == 0);
}

TEST_CASE("robust: turning back short of the tip of an out-and-back follows the return leg") {
  for (const double turn : {2900.0, 2700.0, 2600.0}) {
    for (const bool with_course : {true, false}) {
      CAPTURE(turn);
      CAPTURE(with_course);
      Rider r{RouteTracker(course_through({{0, 0}, {0, 3000}, {0, 0}}))};
      for (double a = 0; a <= turn; a += 5) r.at(0, a, 5, with_course ? std::optional<float>(0.f) : std::nullopt);
      for (double a = turn - 5; a >= 0; a -= 5) r.at(0, a, 5, with_course ? std::optional<float>(180.f) : std::nullopt);
      CHECK(r.wrong_way_fixes <= 2);
      CHECK(r.tr.state().finished);
    }
  }
}

TEST_CASE("robust: turning round after a short GPS gap still raises wrong way") {
  for (const int gap : {4, 10, 30}) {
    for (const bool with_course : {true, false}) {
      CAPTURE(gap);
      CAPTURE(with_course);
      Rider r{RouteTracker(out_and_back())};
      const auto c = [&](float d) { return with_course ? std::optional<float>(d) : std::nullopt; };
      double a = 0;
      for (; a <= 1000; a += 8) r.at(0, a, 8, c(0));
      r.gap(gap);  // turned round during the gap
      for (a = 1000 - 8.0 * (gap - 1); a >= 400; a -= 8) {
        r.at(0, a, 8, c(180));
        CHECK(r.tr.state().along_m < 1010);
      }
      CHECK(r.wrong_way_fixes > 20);
    }
  }
}

TEST_CASE("robust: riding back along a road used once raises wrong way through repeated gaps") {
  Rider r{RouteTracker(course_through({{0, 0}, {0, 3000}}))};
  for (double a = 0; a <= 2000; a += 8) r.at(0, a, 8, 0.f);
  int k = 0;
  for (double a = 1992; a >= 1200; a -= 8, ++k) {
    if (k % 2 == 1) {  // a 4 s gap after every fix
      r.gap(4);
      a -= 32;
    }
    r.at(0, a, 8, 180.f);
  }
  CHECK(r.wrong_way_fixes > 10);
}

TEST_CASE("robust: noisy out-and-backs with heading from travel never get stuck") {
  for (const double speed : {4.0, 6.0}) {
    for (const double sigma : {2.0, 3.0}) {
      int stuck = 0, wrong = 0;
      for (std::uint32_t seed = 1; seed <= 30; ++seed) {
        const RideResult res = ride_route({{0, 0}, {0, 3000}, {0, 0}}, speed, sigma, -1, seed);
        stuck += !res.finished || res.worst_along_error > 60;
        wrong += res.wrong_way_fixes > 0;
      }
      CAPTURE(speed);
      CAPTURE(sigma);
      CHECK(stuck == 0);
      CHECK(wrong == 0);
    }
  }
}

TEST_CASE("robust: navigation started on the return leg with noisy travel heading raises no wrong way") {
  for (const double sigma : {2.0, 3.0}) {
    int wrong = 0;
    for (std::uint32_t seed = 1; seed <= 50; ++seed) {
      Rider r{RouteTracker(out_and_back())};
      r.n = Noise{seed};
      for (double a = 2500; a <= 3990; a += 6) r.at(0, 4000 - a, 6, std::nullopt, sigma);
      wrong += r.wrong_way_fixes > 0;
      CHECK(r.tr.state().finished);
    }
    CAPTURE(sigma);
    CHECK(wrong == 0);
  }
}

TEST_CASE("robust: a 60 s dropout at the turnaround of an out-and-back") {
  for (const bool with_course : {true, false}) {
    CAPTURE(with_course);
    Rider r{RouteTracker(out_and_back())};
    const auto c = [&](float d) { return with_course ? std::optional<float>(d) : std::nullopt; };
    for (double a = 0; a <= 1800; a += 6) r.at(0, a, 6, c(0));
    r.gap(60);  // round the turnaround and 160 m back
    double worst_after_10_fixes = 0;
    int k = 0;
    for (double a = 2166; a <= 3990; a += 6, ++k) {
      r.at(0, 4000 - a, 6, c(180));
      if (k >= 10) worst_after_10_fixes = std::max(worst_after_10_fixes, std::abs(r.tr.state().along_m - a));
    }
    CHECK(r.wrong_way_fixes == 0);
    CHECK(worst_after_10_fixes < 30);
    CHECK(r.tr.state().finished);
  }
}

TEST_CASE("robust: a turn straight after a zigzag is cued once, where it is") {
  // Zigzags of 15 and 21 degrees either side, bends 13 to 37 m apart (closer than the 40 m
  // merge distance), 150 to 600 m long, each straight into a left.
  for (int leg = 13; leg <= 37; leg += 3) {
    for (int zl = 150; zl <= 600; zl += 50) {
      for (const double amp : {15.0, 21.0}) {
        CAPTURE(leg);
        CAPTURE(zl);
        CAPTURE(amp);
        std::vector<std::pair<double, double>> corners{{0, 0}, {0, 100}};
        double x = 0, y = 100;
        for (int i = 0; i < zl / leg; ++i) {
          x += (i % 2 ? -1 : 1) * leg * std::sin(amp * kPi / 180);
          y += leg * std::cos(amp * kPi / 180);
          corners.push_back({x, y});
        }
        const double turn_at = 100 + (zl / leg) * leg;
        corners.push_back({x - 400, y});  // a real left
        auto c = parse(gpx(through(corners)));
        REQUIRE(c.has_value());
        int turns = 0;
        for (const Cue& q : cues_of(*c)) {
          if (!is_turn(q.kind)) continue;
          ++turns;
          CHECK((q.kind == CueKind::kLeft || q.kind == CueKind::kSharpLeft));
          CHECK(std::abs(q.dist_m - turn_at) < 30);
        }
        CHECK(turns == 1);
      }
    }
  }
}
