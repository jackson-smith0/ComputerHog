#include <doctest/doctest.h>

#include <fstream>
#include <sstream>
#include <string>

#include "core/io/gpx.hpp"

namespace {

std::string read_fixture(const char* name) {
  std::ifstream in(std::string(HOG_FIXTURE_DIR) + "/" + name);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

}  // namespace

TEST_CASE("iso8601") {
  auto t = hog::parse_iso8601_utc("2026-06-14T07:00:00Z");
  REQUIRE(t.has_value());
  CHECK(*t == doctest::Approx(1781420400.0));
  auto f = hog::parse_iso8601_utc("2026-06-14T07:00:00.250Z");
  REQUIRE(f.has_value());
  CHECK(*f == doctest::Approx(1781420400.25));
  CHECK(hog::parse_iso8601_utc("1970-01-01T00:00:00Z").value() == doctest::Approx(0.0));
  CHECK(hog::parse_iso8601_utc("2000-03-01T00:00:00Z").value() == doctest::Approx(951868800.0));
  CHECK_FALSE(hog::parse_iso8601_utc("garbage").has_value());
  CHECK_FALSE(hog::parse_iso8601_utc("2026-13-01T00:00:00Z").has_value());
  CHECK_FALSE(hog::parse_iso8601_utc("").has_value());
}

TEST_CASE("fixture parses") {
  auto pts = hog::parse_gpx_track(read_fixture("synthetic_ride.gpx"));
  REQUIRE(pts.size() == 1801);
  CHECK(pts[0].hr == 140);
  CHECK(pts[0].power == 200);
  CHECK(pts[0].cad == 90);
  REQUIRE(pts[0].ele_m.has_value());
  CHECK(*pts[0].ele_m == doctest::Approx(300.0f));
  CHECK(pts[0].temp_c == doctest::Approx(18.0f));
  CHECK(pts[0].pos.lat_deg == doctest::Approx(45.0));
  CHECK(pts[0].pos.lon_deg == doctest::Approx(7.0));
  CHECK(pts[1200].power == 0);
  CHECK(pts[1800].utc_s - pts[0].utc_s == doctest::Approx(1800.0));
}

TEST_CASE("prefixless and prefixed extensions") {
  const char* xml = R"(<?xml version="1.0"?>
<gpx xmlns="http://www.topografix.com/GPX/1/1"
     xmlns:ns3="http://www.garmin.com/xmlschemas/TrackPointExtension/v1">
 <trk><trkseg>
  <trkpt lat="1.5" lon="2.5"><time>2026-06-14T07:00:00Z</time>
   <extensions><ns3:TrackPointExtension><ns3:hr>150</ns3:hr><ns3:cad>88</ns3:cad>
   </ns3:TrackPointExtension></extensions></trkpt>
  <trkpt lat="1.6" lon="2.6"><time>2026-06-14T07:00:01Z</time>
   <extensions><TrackPointExtension><hr>151</hr></TrackPointExtension><power>240</power>
   </extensions></trkpt>
  <trkpt lat="1.7" lon="2.7"><ele>10</ele></trkpt>
 </trkseg><trkseg>
  <trkpt lat="1.8" lon="2.8"><time>2026-06-14T07:00:05Z</time></trkpt>
 </trkseg></trk>
</gpx>)";
  auto pts = hog::parse_gpx_track(xml);
  REQUIRE(pts.size() == 3);  // the point without <time> is dropped
  CHECK(pts[0].hr == 150);
  CHECK(pts[0].cad == 88);
  CHECK_FALSE(pts[0].power.has_value());
  CHECK_FALSE(pts[0].ele_m.has_value());
  CHECK(pts[1].hr == 151);
  CHECK(pts[1].power == 240);
  CHECK(pts[2].pos.lat_deg == doctest::Approx(1.8));
  CHECK_FALSE(pts[2].hr.has_value());
}

TEST_CASE("malformed xml gives empty vector") {
  CHECK(hog::parse_gpx_track("<gpx><trk><trkseg><trkpt lat=").empty());
  CHECK(hog::parse_gpx_track("").empty());
  CHECK(hog::parse_gpx_track("<notgpx/>").empty());
}

TEST_CASE("out-of-range extension numbers are ignored, not cast") {
  const char* xml = R"(<?xml version="1.0"?>
<gpx xmlns="http://www.topografix.com/GPX/1/1">
 <trk><trkseg>
  <trkpt lat="1.5" lon="2.5"><ele>1e300</ele><time>2026-06-14T07:00:00Z</time>
   <extensions><hr>1e300</hr><cad>nan</cad><power>-inf</power><atemp>inf</atemp></extensions></trkpt>
  <trkpt lat="1.6" lon="2.6"><ele>12.5</ele><time>2026-06-14T07:00:01Z</time>
   <extensions><hr>150.7</hr><cad>90</cad><power>250</power><atemp>21</atemp></extensions></trkpt>
 </trkseg></trk>
</gpx>)";
  auto pts = hog::parse_gpx_track(xml);
  REQUIRE(pts.size() == 2);
  CHECK_FALSE(pts[0].ele_m.has_value());
  CHECK_FALSE(pts[0].hr.has_value());
  CHECK_FALSE(pts[0].cad.has_value());
  CHECK_FALSE(pts[0].power.has_value());
  CHECK_FALSE(pts[0].temp_c.has_value());
  CHECK(pts[1].ele_m == doctest::Approx(12.5f));
  CHECK(pts[1].hr == 150);
  CHECK(pts[1].cad == 90);
  CHECK(pts[1].power == 250);
  CHECK(pts[1].temp_c == doctest::Approx(21.f));
}
