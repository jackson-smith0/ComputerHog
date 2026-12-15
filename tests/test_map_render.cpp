#include <doctest/doctest.h>

#include <chrono>
#include <cmath>
#include <string>
#include <vector>

#include "core/map/map_camera.hpp"
#include "core/map/map_feature.hpp"
#include "core/map/map_renderer.hpp"
#include "core/map/map_bench.hpp"
#include "core/map/map_reuse.hpp"
#include "core/map/map_style.hpp"
#include "core/map/raster.hpp"
#include "core/nav/course.hpp"
#include "core/nav/route_geometry.hpp"
#include "tests/alloc_counter.hpp"
#include "tests/map_fixtures.hpp"

using namespace hog;

namespace {

constexpr int kW = 240, kH = 194;  // the map area between the turn banner and the field strip

std::uint16_t col(MapFeature f, bool dark) { return rgb565(feature_style(f, dark).color); }
std::uint16_t land(bool dark) { return rgb565(map_palette(dark).land); }

MapFeature cls(std::initializer_list<std::string_view> tags) {
  const std::vector<std::string_view> v(tags);
  return classify(v);
}

struct Town {
  MemoryMapSource src;
  Town() { mapfix::build_town(src); }
};

Town& town() {
  static Town t;
  return t;
}

// North up, rider at (0, 40), 2.6 m a pixel, rider 70 % down the map: the mockup's first view.
MapCamera street_cam(float heading = 0, double m_per_px = 2.6, LatLon at = mapfix::at(0, 40)) {
  return MapCamera(at, heading, 1.0 / m_per_px, kW / 2.0, 0.7 * kH);
}

std::uint16_t pixel_at(const Canvas565& c, const MapCamera& cam, double x_m, double y_m) {
  const MapPoint p = cam.project(mapfix::at(x_m, y_m));
  const int x = static_cast<int>(std::floor(p.x)), y = static_cast<int>(std::floor(p.y));
  REQUIRE(x >= 0);
  REQUIRE(x < c.width());
  REQUIRE(y >= 0);
  REQUIRE(y < c.height());
  return c.at(x, y);
}

int count(const Canvas565& c, std::uint16_t v) {
  int n = 0;
  for (int y = 0; y < c.height(); ++y)
    for (int x = 0; x < c.width(); ++x) n += c.at(x, y) == v;
  return n;
}

}  // namespace

TEST_CASE("map: classify OSM tags") {
  CHECK(cls({"highway=primary"}) == MapFeature::kPrimary);
  CHECK(cls({"highway=trunk_link"}) == MapFeature::kMotorway);
  CHECK(cls({"highway=residential", "name=Elm St"}) == MapFeature::kResidential);
  CHECK(cls({"highway=path"}) == MapFeature::kPath);
  CHECK(cls({"highway=path", "bicycle=designated"}) == MapFeature::kCycleway);
  CHECK(cls({"bicycle=designated", "highway=footway"}) == MapFeature::kCycleway);
  CHECK(cls({"highway=pedestrian", "area=yes"}) == MapFeature::kFootway);
  CHECK(cls({"leisure=park", "highway=footway"}) == MapFeature::kFootway);  // highway wins
  CHECK(cls({"natural=water"}) == MapFeature::kWater);
  CHECK(cls({"waterway=stream"}) == MapFeature::kStream);
  CHECK(cls({"landuse=forest"}) == MapFeature::kWood);
  CHECK(cls({"building=yes"}) == MapFeature::kNone);
  CHECK(cls({}) == MapFeature::kNone);
  CHECK(is_area(MapFeature::kPark));
  CHECK_FALSE(is_area(MapFeature::kRiver));
  CHECK(is_road(MapFeature::kTrack));
  CHECK_FALSE(is_road(MapFeature::kWater));
}

TEST_CASE("map: camera puts the centre at (cx, cy) and turns with the heading") {
  const LatLon c = mapfix::at(0, 0);
  const MapCamera north(c, 0, 0.5, 120, 100);
  MapPoint p = north.project(c);
  CHECK(p.x == doctest::Approx(120).epsilon(1e-4));
  CHECK(p.y == doctest::Approx(100).epsilon(1e-4));
  p = north.project(mapfix::at(0, 100));  // 100 m north: 50 px up
  CHECK(p.x == doctest::Approx(120).epsilon(1e-3));
  CHECK(p.y == doctest::Approx(50).epsilon(1e-3));
  p = north.project(mapfix::at(100, 0));  // 100 m east: 50 px right
  CHECK(p.x == doctest::Approx(170).epsilon(1e-3));

  const MapCamera east(c, 90, 0.5, 120, 100);  // riding east: east is up, north is left
  p = east.project(mapfix::at(100, 0));
  CHECK(p.x == doctest::Approx(120).epsilon(1e-3));
  CHECK(p.y == doctest::Approx(50).epsilon(1e-3));
  p = east.project(mapfix::at(0, 100));
  CHECK(p.x == doctest::Approx(70).epsilon(1e-3));

  const MapCamera tilted(c, 37, 0.8, 120, 100);
  const LatLon q = tilted.unproject(tilted.project(mapfix::at(-321, 456)));
  const LatLon want = mapfix::at(-321, 456);
  CHECK(q.lat_deg == doctest::Approx(want.lat_deg).epsilon(1e-9));
  CHECK(q.lon_deg == doctest::Approx(want.lon_deg).epsilon(1e-9));
}

TEST_CASE("map: visible box holds every screen corner, also when rotated") {
  const MapCamera cam = street_cam(63);
  const GeoBox b = cam.visible_box(kW, kH);
  for (MapPoint corner : {MapPoint{0, 0}, MapPoint{kW, 0}, MapPoint{0, kH}, MapPoint{kW, kH}}) {
    const LatLon p = cam.unproject(corner);
    CHECK(p.lat_deg >= b.min_lat - 1e-12);
    CHECK(p.lat_deg <= b.max_lat + 1e-12);
    CHECK(p.lon_deg >= b.min_lon - 1e-12);
    CHECK(p.lon_deg <= b.max_lon + 1e-12);
  }
}

TEST_CASE("map: camera lines up with the route line of map_geometry()") {
  Course c;
  for (double d = 0; d <= 1000; d += 20) {
    CoursePoint p;
    p.pos = mapfix::at(d * 0.6, d * 0.8);  // heading about 37 degrees
    c.pts.push_back(p);
  }
  finalize_course(c);
  const LatLon rider = mapfix::at(120, 160);  // 200 m along
  const int w = 240, h = 200;
  const double ahead_m = 400;
  const float heading = 37;
  const MapGeometry g = map_geometry(c, rider, heading, 200, ahead_m, w, h);
  REQUIRE(g.ahead.size() > 3);
  const double rider_y = 3.0 * h / 4.0;
  const MapCamera cam(rider, heading, rider_y / ahead_m, w / 2.0, rider_y);
  const std::size_t i = 15;  // 300 m along, 100 m ahead of the rider
  const MapPoint p = cam.project(c.pts[i].pos);
  bool found = false;
  for (const ScreenPoint& s : g.ahead) {
    if (std::abs(s.x - p.x) <= 1.0f && std::abs(s.y - p.y) <= 1.0f) found = true;
  }
  CHECK(found);
}

TEST_CASE("raster: polygons fill by pixel centres, with holes") {
  std::vector<std::uint16_t> buf(100 * 100, 0);
  Canvas565 c(buf.data(), 100, 100);
  const std::vector<MapPoint> sq = {{10, 10}, {20, 10}, {20, 20}, {10, 20}};
  c.fill_polygon(sq, {}, 7);
  CHECK(count(c, 7) == 100);
  CHECK(c.at(10, 10) == 7);
  CHECK(c.at(19, 19) == 7);
  CHECK(c.at(20, 20) == 0);

  c.fill(0);
  const std::vector<MapPoint> ring_hole = {{0, 0},   {40, 0},  {40, 40}, {0, 40},
                                           {10, 10}, {30, 10}, {30, 30}, {10, 30}};
  const std::vector<std::uint32_t> rings = {4, 4};
  c.fill_polygon(ring_hole, rings, 5);
  CHECK(count(c, 5) == 40 * 40 - 20 * 20);
  CHECK(c.at(20, 20) == 0);

  // Partly off the canvas: clipped, no crash.
  c.fill(0);
  const std::vector<MapPoint> big = {{-1e6f, -1e6f}, {1e6f, -1e6f}, {1e6f, 50}, {-1e6f, 50}};
  c.fill_polygon(big, {}, 3);
  CHECK(count(c, 3) == 100 * 50);
}

TEST_CASE("raster: thick lines, clipping and dashes") {
  std::vector<std::uint16_t> buf(200 * 100, 0);
  Canvas565 c(buf.data(), 200, 100);
  const std::vector<MapPoint> h = {{20, 50}, {180, 50}};
  c.stroke(h, 4, 9);
  for (int y = 48; y < 52; ++y) CHECK(c.at(100, y) == 9);
  CHECK(c.at(100, 46) == 0);
  CHECK(c.at(100, 53) == 0);
  CHECK(c.at(181, 50) == 9);  // round end reaches past the last point by the half width
  CHECK(c.at(183, 50) == 0);

  // A 1 px diagonal line leaves no gaps: one pixel in every column it crosses.
  c.fill(0);
  const std::vector<MapPoint> diag = {{0.5f, 0.5f}, {199.5f, 60.5f}};
  c.stroke(diag, 1, 2);
  for (int x = 0; x < 200; ++x) {
    int n = 0;
    for (int y = 0; y < 100; ++y) n += c.at(x, y) == 2;
    INFO("column " << x);
    CHECK(n >= 1);
  }

  // Far outside: nothing drawn. Crossing from far away: drawn where visible.
  c.fill(0);
  const std::vector<MapPoint> away = {{-5000, -5000}, {-4000, -4500}};
  c.stroke(away, 6, 4);
  CHECK(count(c, 4) == 0);
  const std::vector<MapPoint> across = {{-1e6f, 30}, {1e6f, 30}};
  c.stroke(across, 2, 4);
  for (int x = 0; x < 200; ++x) CHECK(c.at(x, 30) == 4);

  // Dashed: on and off along the line.
  c.fill(0);
  c.stroke(h, 2, 6, 10, 6);
  int on = 0, off = 0;
  for (int x = 25; x < 175; ++x) (c.at(x, 50) == 6 ? on : off)++;
  CHECK(on > 60);
  CHECK(off > 25);
}

TEST_CASE("map: renders the town, north up") {
  std::vector<std::uint16_t> buf(kW * kH);
  Canvas565 c(buf.data(), kW, kH);
  MapRenderer r;
  const MapCamera cam = street_cam(0, 2.6, mapfix::at(0, 200));
  const MapRenderStats st = r.render(town().src, cam, c, true);
  CHECK(st.drawn > 30);
  CHECK(st.drawn <= st.ways);

  CHECK(pixel_at(c, cam, 0, 200) == col(MapFeature::kPrimary, true));  // Main St under the rider
  CHECK(pixel_at(c, cam, -150, 220) == col(MapFeature::kResidential, true));  // Elm St
  CHECK(pixel_at(c, cam, 280, 260) == col(MapFeature::kPark, true));          // Mill Park
  CHECK(pixel_at(c, cam, 220, 295) == land(true));                            // the pond is a hole
  CHECK(pixel_at(c, cam, -200, mapfix::river_y(-200)) == col(MapFeature::kWater, true));
  CHECK(pixel_at(c, cam, -75, 160) == land(true));  // a block
  CHECK(pixel_at(c, cam, 0, mapfix::river_y(0)) ==
        col(MapFeature::kPrimary, true));  // bridge over water
  CHECK(mapfix::write_bmp(std::string(HOG_BUILD_DIR) + "/map_preview_dark.bmp", c));
}

TEST_CASE("map: heading up turns the streets") {
  std::vector<std::uint16_t> buf(kW * kH);
  Canvas565 c(buf.data(), kW, kH);
  MapRenderer r;
  const MapCamera cam = street_cam(90);  // riding east
  r.render(town().src, cam, c, true);
  // Main St runs north from the rider: on screen it goes left.
  const MapPoint p = cam.project(mapfix::at(0, 150));
  CHECK(p.x < kW / 2.0f - 30);
  CHECK(pixel_at(c, cam, 0, 150) == col(MapFeature::kPrimary, true));
  CHECK(pixel_at(c, cam, 75, 150) == land(true));
}

TEST_CASE("map: zoomed out, small streets drop out and major roads stay") {
  std::vector<std::uint16_t> buf(kW * kH);
  Canvas565 c(buf.data(), kW, kH);
  MapRenderer r;
  const MapCamera near = street_cam(0, 2.6);
  const MapRenderStats a = r.render(town().src, near, c, true);
  const MapCamera far = street_cam(0, 20);
  const MapRenderStats b = r.render(town().src, far, c, true);
  CHECK(b.ways > a.ways);   // a wider view hands over more ways
  CHECK(b.drawn < b.ways);  // but residential streets are left out
  CHECK(pixel_at(c, far, -450, -330) == col(MapFeature::kSecondary, true));  // Oak Ave
  CHECK(pixel_at(c, far, -900, -165) == land(true));                         // Ash St is gone
}

TEST_CASE("map: light theme outlines the roads") {
  std::vector<std::uint16_t> buf(kW * kH);
  Canvas565 c(buf.data(), kW, kH);
  MapRenderer r;
  const MapCamera cam = street_cam(0, 2.6, mapfix::at(0, 200));
  r.render(town().src, cam, c, false);
  CHECK(pixel_at(c, cam, -150, 220) == col(MapFeature::kResidential, false));
  CHECK(count(c, rgb565(feature_style(MapFeature::kResidential, false).casing)) > 300);
  CHECK(pixel_at(c, cam, 280, 260) == col(MapFeature::kPark, false));
  CHECK(mapfix::write_bmp(std::string(HOG_BUILD_DIR) + "/map_preview_light.bmp", c));
}

TEST_CASE("map: a warmed-up renderer draws without allocating") {
  std::vector<std::uint16_t> buf(kW * kH);
  Canvas565 c(buf.data(), kW, kH);
  MapRenderer r;
  const MapCamera cam = street_cam(25);
  r.render(town().src, cam, c, true);
  const std::size_t before = alloc::count();
  const auto t0 = std::chrono::steady_clock::now();
  r.render(town().src, cam, c, true);
  const auto us =
      std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0)
          .count();
  CHECK(alloc::count() == before);
  MESSAGE("street view render on the host: " << us << " us");
}

TEST_CASE("map: sea under land, lakes on land (coastal maps)") {
  MemoryMapSource m;
  // Official Mapsforge maps cover the sea with natural=sea and put natural=nosea land on top.
  m.add(MapFeature::kSea, "",
        {mapfix::at(-3000, -3000), mapfix::at(3000, -3000), mapfix::at(3000, 3000),
         mapfix::at(-3000, 3000), mapfix::at(-3000, -3000)});
  m.add(MapFeature::kLand, "",
        {mapfix::at(-3000, -3000), mapfix::at(0, -3000), mapfix::at(0, 3000),
         mapfix::at(-3000, 3000), mapfix::at(-3000, -3000)});
  m.add(MapFeature::kWater, "Pond",
        {mapfix::at(-200, -50), mapfix::at(-100, -50), mapfix::at(-100, 50), mapfix::at(-200, 50),
         mapfix::at(-200, -50)});
  m.add(MapFeature::kRiver, "", {mapfix::at(0, -3000), mapfix::at(0, 3000)});  // the coastline
  CHECK(cls({"natural=sea"}) == MapFeature::kSea);
  CHECK(cls({"natural=nosea"}) == MapFeature::kLand);
  CHECK(cls({"natural=coastline"}) == MapFeature::kRiver);
  for (bool dark : {true, false}) {
    std::vector<std::uint16_t> buf(kW * kH);
    Canvas565 c(buf.data(), kW, kH);
    MapRenderer r;
    const MapCamera cam(mapfix::at(0, 0), 0, 1 / 2.6, kW / 2.0, kH / 2.0);
    r.render(m, cam, c, dark);
    CHECK(pixel_at(c, cam, 200, 0) == col(MapFeature::kSea, dark));
    CHECK(pixel_at(c, cam, -60, 0) == col(MapFeature::kLand, dark));
    CHECK(pixel_at(c, cam, -150, 0) == col(MapFeature::kWater, dark));
  }
}

TEST_CASE("map: the last image moves with the rider until it must be drawn again") {
  const MapFrame a{mapfix::at(0, 0), 0, 0.5, true};
  CHECK(map_reuse(std::nullopt, a, 120, 100, 12, 3).redraw);
  MapReuse r = map_reuse(a, a, 120, 100, 12, 3);
  CHECK_FALSE(r.redraw);
  CHECK(r.dx == doctest::Approx(0).epsilon(1e-3));
  // 10 m north at 0.5 px/m: the old image's centre is now 5 px below the rider.
  r = map_reuse(a, MapFrame{mapfix::at(0, 10), 0, 0.5, true}, 120, 100, 12, 3);
  CHECK_FALSE(r.redraw);
  CHECK(r.dx == doctest::Approx(0).epsilon(1e-3));
  CHECK(r.dy == doctest::Approx(5).epsilon(1e-3));
  CHECK(map_reuse(a, MapFrame{mapfix::at(0, 30), 0, 0.5, true}, 120, 100, 12, 3).redraw);  // 15 px
  CHECK(map_reuse(a, MapFrame{mapfix::at(0, 0), 5, 0.5, true}, 120, 100, 12, 3).redraw);   // turned
  CHECK_FALSE(map_reuse(MapFrame{mapfix::at(0, 0), 359, 0.5, true}, MapFrame{mapfix::at(0, 0), 1, 0.5, true}, 120, 100, 12, 3).redraw);
  CHECK(map_reuse(a, MapFrame{mapfix::at(0, 0), 0, 0.6, true}, 120, 100, 12, 3).redraw);   // zoom
  CHECK(map_reuse(a, MapFrame{mapfix::at(0, 0), 0, 0.5, false}, 120, 100, 12, 3).redraw);  // theme
}

TEST_CASE("map: the map heading holds through GNSS course wobble") {
  CHECK(steady_heading(std::nullopt, 42, 8) == 42);
  CHECK(steady_heading(40.0f, 47, 8) == 40);    // wobble: keep the shown heading
  CHECK(steady_heading(40.0f, 33, 8) == 40);
  CHECK(steady_heading(40.0f, 49, 8) == 49);    // a real turn: follow it
  CHECK(steady_heading(356.0f, 3, 8) == 356);   // across north
  CHECK(steady_heading(356.0f, 6, 8) == 6);
  // A 1 Hz course wobbling +-5 degrees around 90 never moves the map.
  float shown = 90;
  int changes = 0;
  for (int i = 0; i < 60; ++i) {
    const float next = steady_heading(shown, 90 + ((i % 2) ? 5.0f : -5.0f) * (i % 3 == 0 ? 0.5f : 1.0f), 8);
    changes += next != shown;
    shown = next;
  }
  CHECK(changes == 0);
}

TEST_CASE("map: the device benchmark draws every view") {
  // The test town sits in Boston, so the Boston views have streets in them.
  MemoryMapSource src;
  mapfix::build_town(src);
  std::vector<MapBenchResult> got;
  std::uint64_t t = 0;
  run_map_bench(src, map_bench_views(), [&t] { return t += 1000; },
                [&got](const MapBenchResult& r) { got.push_back(r); });
  REQUIRE(got.size() == map_bench_views().size());
  CHECK(got[0].cold_us == 1000);
  CHECK(got[0].stats.drawn > 0);  // Boston core 300 m
}

TEST_CASE("map: the float projection of map file points matches the exact one") {
  for (float heading : {0.0f, 37.0f, 200.0f}) {
    const MapCamera cam({42.3555123, -71.0605987}, heading, 0.75, 136, 188);
    for (int dy = -3000; dy <= 3000; dy += 750) {
      for (int dx = -3000; dx <= 3000; dx += 750) {
        const std::int32_t lat = 42355512 + dy, lon = -71060599 + dx;
        const MapPoint a = cam.project({lat / 1e6, lon / 1e6});
        const MapPoint b = cam.project_e6(lat, lon);
        CHECK(std::abs(a.x - b.x) < 0.05f);
        CHECK(std::abs(a.y - b.y) < 0.05f);
      }
    }
  }
}
