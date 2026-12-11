#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <string>

#include "core/io/gpx.hpp"
#include "nav_fixtures.hpp"

using namespace hog;

namespace {

std::optional<Course> load(const char* name) { return parse_course(navfix::read(name), "fallback"); }

void check_route_cues(const Course& c) {
  const auto& want = navfix::route_cues();
  REQUIRE(c.cues.size() == want.size());
  for (std::size_t i = 0; i < want.size(); ++i) {
    CAPTURE(i);
    CHECK(c.cues[i].kind == want[i].kind);
    CHECK(std::abs(c.cues[i].dist_m - want[i].dist_m) < 5);
  }
}

}  // namespace

TEST_CASE("course: strava gpx has points, elevation, no cues") {
  const auto c = load("nav_route.gpx");
  REQUIRE(c.has_value());
  CHECK(c->pts.size() > 2000);
  CHECK(c->length_m() == doctest::Approx(navfix::kRouteLength).epsilon(100.0 / navfix::kRouteLength));
  CHECK(c->has_elevation);
  CHECK(c->total_ascent_m() == doctest::Approx(navfix::kRouteAscent).epsilon(0.03));
  CHECK(c->cues.empty());
  CHECK_FALSE(c->cues_from_file);
  CHECK(c->name == "ComputerHog test route");
  CHECK(c->pts.front().dist_m == 0);
  CHECK(c->pts.back().dist_m == doctest::Approx(c->length_m()));
}

TEST_CASE("course: tcx course points become cues") {
  const auto c = load("nav_route_cues.tcx");
  REQUIRE(c.has_value());
  CHECK(c->cues_from_file);
  CHECK(c->name == "ComputerHog test route");
  check_route_cues(*c);
  CHECK(c->cues[2].note == "Slight right");
}

TEST_CASE("course: rwgps gpx waypoints become cues") {
  const auto c = load("nav_route_rwgps.gpx");
  REQUIRE(c.has_value());
  CHECK(c->cues_from_file);
  check_route_cues(*c);
  CHECK(c->cues[0].note == "Turn right");
}

TEST_CASE("course: same route in every format has the same line") {
  const auto g = load("nav_route.gpx");
  const auto t = load("nav_route_cues.tcx");
  REQUIRE(g.has_value());
  REQUIRE(t.has_value());
  CHECK(std::abs(g->length_m() - t->length_m()) < 5);
  CHECK(std::abs(g->total_ascent_m() - t->total_ascent_m()) < 2);
}

TEST_CASE("course: no elevation imports, has_elevation false") {
  const auto c = load("nav_flat_noele.gpx");
  REQUIRE(c.has_value());
  CHECK_FALSE(c->has_elevation);
  CHECK(c->total_ascent_m() == 0);
  CHECK(c->length_m() == doctest::Approx(3000).epsilon(0.01));
  CHECK(c->name == "Flat no elevation");
}

TEST_CASE("course: untimed points are kept") {
  const std::string xml = navfix::read_text("nav_route.gpx");
  CHECK(parse_gpx_track(xml).empty());  // the ride reader needs <time>
  const auto c = parse_course_gpx(xml);
  REQUIRE(c.has_value());
  CHECK(c->pts.size() > 2000);
}

TEST_CASE("course: malformed, empty, single point and non-xml input give nothing") {
  auto bytes = [](std::string_view s) { return std::vector<std::uint8_t>(s.begin(), s.end()); };
  CHECK_FALSE(parse_course(bytes(""), "x").has_value());
  CHECK_FALSE(parse_course(bytes("<gpx>"), "x").has_value());
  CHECK_FALSE(parse_course(bytes("<gpx><trk><trkseg><trkpt lat=\"45\" lon=\"7\"/></trkseg></trk></gpx>"), "x")
                  .has_value());
  const std::vector<std::uint8_t> png = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n', 0, 0, 0, 0};
  CHECK_FALSE(parse_course(png, "x").has_value());
}

TEST_CASE("course: unnamed route takes the fallback name") {
  const std::string xml =
      "<gpx><trk><trkseg><trkpt lat=\"45\" lon=\"7\"/><trkpt lat=\"45.001\" lon=\"7\"/></trkseg></trk></gpx>";
  const auto c = parse_course(std::vector<std::uint8_t>(xml.begin(), xml.end()), "my_file");
  REQUIRE(c.has_value());
  CHECK(c->name == "my_file");
  CHECK(c->length_m() == doctest::Approx(111.2).epsilon(0.01));
}

TEST_CASE("course: sniff detects gpx, tcx and fit") {
  CHECK(sniff_course_format(navfix::read("nav_route.gpx")) == CourseFormat::kGpx);
  CHECK(sniff_course_format(navfix::read("nav_route_cues.tcx")) == CourseFormat::kTcx);
  CHECK(sniff_course_format(navfix::read("nav_route.fit")) == CourseFormat::kFit);
  const std::vector<std::uint8_t> junk = {'h', 'e', 'l', 'l', 'o'};
  CHECK_FALSE(sniff_course_format(junk).has_value());
}

TEST_CASE("course: consecutive duplicate points are dropped") {
  Course c;
  c.pts = {{{45, 7}, 100.f, 0}, {{45, 7}, 100.f, 0}, {{45.001, 7}, 101.f, 0}, {{45.001, 7}, 101.f, 0}};
  finalize_course(c);
  CHECK(c.pts.size() == 2);
  CHECK(c.pts[1].dist_m == doctest::Approx(111.2).epsilon(0.01));
}

TEST_CASE("course: fit course matches the tcx route") {
  const auto f = load("nav_route.fit");
  const auto t = load("nav_route_cues.tcx");
  REQUIRE(f.has_value());
  REQUIRE(t.has_value());
  CHECK(f->name == "ComputerHog test route");
  CHECK(std::abs(f->length_m() - t->length_m()) < 5);
  CHECK(std::abs(f->total_ascent_m() - t->total_ascent_m()) < 2);
  CHECK(f->cues_from_file);
  check_route_cues(*f);
}

TEST_CASE("course: fit course point types follow the FIT profile") {
  // FIT profile course_point enum (also fitdecode's profile.py).
  CHECK(cue_kind_from_fit_type(6) == CueKind::kLeft);
  CHECK(cue_kind_from_fit_type(7) == CueKind::kRight);
  CHECK(cue_kind_from_fit_type(16) == CueKind::kLeft);   // left_fork
  CHECK(cue_kind_from_fit_type(17) == CueKind::kRight);  // right_fork
  CHECK(cue_kind_from_fit_type(19) == CueKind::kSlightLeft);
  CHECK(cue_kind_from_fit_type(20) == CueKind::kSharpLeft);
  CHECK(cue_kind_from_fit_type(21) == CueKind::kSlightRight);
  CHECK(cue_kind_from_fit_type(22) == CueKind::kSharpRight);
  CHECK(cue_kind_from_fit_type(23) == CueKind::kUTurn);
  CHECK(cue_kind_from_fit_type(18) == CueKind::kGeneric);  // middle_fork
  CHECK(cue_kind_from_fit_type(255) == CueKind::kGeneric);
}

TEST_CASE("course: fit course point kinds come from the type, not only the note") {
  // Blank the notes that name a direction, so only the type field can give slight and sharp.
  auto bytes = navfix::read("nav_route.fit");
  for (const std::string note : {"Slight right", "Sharp left"}) {
    const auto at = std::search(bytes.begin(), bytes.end(), note.begin(), note.end());
    REQUIRE(at != bytes.end());
    std::fill(at, at + static_cast<std::ptrdiff_t>(note.size()), std::uint8_t{0});
  }
  // The file CRC no longer matches; the reader must not need it for this check.
  const auto f = parse_course(bytes, "blank notes");
  REQUIRE(f.has_value());
  check_route_cues(*f);
}

TEST_CASE("course: fit with compressed timestamps and developer fields reads every point") {
  // The fixture's second record uses a compressed-timestamp header and the others carry a
  // developer field; all of them must be read.
  const auto f = load("nav_route.fit");
  const auto t = load("nav_route_cues.tcx");
  REQUIRE(f.has_value());
  REQUIRE(t.has_value());
  CHECK(f->pts.size() == t->pts.size());
}

TEST_CASE("course: truncated fit course gives the part before the cut or nothing") {
  auto bytes = navfix::read("nav_route.fit");
  bytes.resize(bytes.size() * 6 / 10);
  const auto f = parse_course(bytes, "cut");
  if (f) {
    CHECK(f->length_m() > 0.5 * navfix::kRouteLength);
    CHECK(f->length_m() < 0.7 * navfix::kRouteLength);
  }
  bytes.resize(20);
  CHECK_FALSE(parse_course(bytes, "cut").has_value());
}
