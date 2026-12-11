// Navigation against hostile or unusual input: big files, bad coordinates, glitchy GPS.
#include <doctest/doctest.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "alloc_counter.hpp"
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
