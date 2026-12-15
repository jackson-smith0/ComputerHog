#include <doctest/doctest.h>

#include <chrono>
#include <cstdlib>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "core/map/map_camera.hpp"
#include "core/map/map_renderer.hpp"
#include "core/map/map_style.hpp"
#include "core/map/map_library.hpp"
#include "core/map/mapsforge_source.hpp"
#include "tests/alloc_counter.hpp"
#include "tests/map_fixtures.hpp"

using namespace hog;

namespace {

std::string fixture(const char* name) { return std::string(HOG_FIXTURE_DIR) + "/maps/" + name; }

struct Got {
  MapFeature feature;
  std::string name;
  std::vector<LatLon> pts;
  std::vector<std::uint32_t> rings;
};

class Collect final : public MapWayVisitor {
 public:
  std::vector<Got> ways;
  // Tiles the writer marks as all sea come as a kSea square; counted apart.
  int sea = 0;
  void way(const MapWay& w) override {
    if (w.feature == MapFeature::kSea && w.name.empty() && w.size() == 5) {
      ++sea;
      return;
    }
    std::vector<LatLon> pts;
    for (std::size_t i = 0; i < w.size(); ++i) pts.push_back(w.point(i));
    ways.push_back({w.feature, std::string(w.name), std::move(pts), {w.rings.begin(), w.rings.end()}});
  }
};

GeoBox around(LatLon p, double d = 1e-6) {
  return {p.lat_deg - d, p.lon_deg - d, p.lat_deg + d, p.lon_deg + d};
}

// m_per_px that MapsforgeSource::zoom_for() turns into `zoom` at latitude `lat`.
double mpp_for_zoom(int zoom, double lat) {
  return 156543.03392804097 * std::cos(lat * 3.14159265358979 / 180) / std::pow(2.0, zoom);
}

void check_square(const char* file) {
  MapsforgeSource m;
  REQUIRE(m.open(fixture(file)));
  // Zooms 8 to 11 read base tiles of zoom 10, which hold the whole square; from zoom 12 the
  // writer cuts it at the smaller tiles' edges.
  for (int zoom : {8, 10, 11}) {
    Collect c;
    m.ways_in(around({-0.05, 0.05}, 0.04), mpp_for_zoom(zoom, 0), c);
    INFO(file << " zoom " << zoom);
    CHECK(m.stats().errors == 0);
    REQUIRE(c.ways.size() >= 1);
    const Got& w = c.ways[0];
    CHECK(w.feature == MapFeature::kMotorway);
    REQUIRE(w.pts.size() == 5);
    const LatLon want[5] = {{0, 0}, {0, 0.1}, {-0.1, 0.1}, {-0.1, 0}, {0, 0}};
    for (int i = 0; i < 5; ++i) {
      CHECK(w.pts[i].lat_deg == doctest::Approx(want[i].lat_deg).epsilon(1e-6));
      CHECK(w.pts[i].lon_deg == doctest::Approx(want[i].lon_deg).epsilon(1e-6));
    }
  }
}

int differing(const Canvas565& a, const Canvas565& b) {
  int n = 0;
  for (int y = 0; y < a.height(); ++y)
    for (int x = 0; x < a.width(); ++x) n += a.at(x, y) != b.at(x, y);
  return n;
}

}  // namespace

TEST_CASE("mapsforge: upstream file with data (v3, debug info, UTF-8 names)") {
  MapsforgeSource m;
  REQUIRE(m.open(fixture("mapsforge_with_data.map")));
  const GeoBox b = m.bounds();
  CHECK(b.min_lat == doctest::Approx(0));
  CHECK(b.max_lat == doctest::Approx(0.08));
  CHECK(b.max_lon == doctest::Approx(0.08));
  CHECK(m.contains({0.04, 0.04}));
  CHECK_FALSE(m.contains({0.5, 0.04}));
  // As mapsforge's own MapFileWithDataTest: the whole way at zooms 6 to 11.
  for (int zoom = 6; zoom <= 11; ++zoom) {
    Collect c;
    m.ways_in(around({0.04, 0.04}), mpp_for_zoom(zoom, 0.04), c);
    INFO("zoom " << zoom);
    CHECK(m.stats().errors == 0);
    REQUIRE(c.ways.size() == 1);
    const Got& w = c.ways[0];
    CHECK(w.feature == MapFeature::kMotorway);
    CHECK(w.name == "\xC3\x84\xC3\x96\xC3\x9C");  // ÄÖÜ
    REQUIRE(w.pts.size() == 3);
    const LatLon want[3] = {{0, 0}, {0.04, 0.08}, {0.08, 0}};
    for (int i = 0; i < 3; ++i) {
      CHECK(std::abs(w.pts[i].lat_deg - want[i].lat_deg) < 1e-6);
      CHECK(std::abs(w.pts[i].lon_deg - want[i].lon_deg) < 1e-6);
    }
  }
}

TEST_CASE("mapsforge: a way stored in two tiles comes once") {
  MapsforgeSource m;
  REQUIRE(m.open(fixture("crossing.map")));  // Edge St, not clipped, in two zoom 14 tiles
  Collect c;
  m.ways_in(GeoBox{42.3599, -71.063, 42.3601, -71.056}, 2.6, c);
  CHECK(m.stats().tiles == 2);
  CHECK(m.stats().duplicates == 1);
  REQUIRE(c.ways.size() == 1);
  CHECK(c.ways[0].name == "Edge St");
  CHECK(c.ways[0].pts.size() == 2);
}

TEST_CASE("mapsforge: single and double delta coordinate encoding (v4)") {
  check_square("mapsforge_single_delta_encoding.map");
  check_square("mapsforge_double_delta_encoding.map");
}

TEST_CASE("mapsforge: empty map, missing file, outside the map") {
  MapsforgeSource m;
  REQUIRE(m.open(fixture("mapsforge_empty.map")));
  Collect c;
  m.ways_in(around({1.0, 1.0}, 0.01), 2.6, c);
  CHECK(c.ways.empty());
  CHECK(c.sea == 1);  // nothing but open sea there
  CHECK(m.stats().errors == 0);

  MapsforgeSource none;
  CHECK_FALSE(none.open(fixture("no_such.map")));
  CHECK_FALSE(none.is_open());
  Collect c2;
  none.ways_in(around({1.0, 1.0}), 2.6, c2);
  CHECK(c2.ways.empty());

  MapsforgeSource town;
  REQUIRE(town.open(fixture("town.map")));
  Collect c3;
  town.ways_in(around({10.0, 10.0}, 0.01), 2.6, c3);  // far away
  CHECK(c3.ways.empty());
  CHECK(town.stats().tiles == 0);
}

TEST_CASE("mapsforge: zoom follows the scale") {
  MapsforgeSource m;
  REQUIRE(m.open(fixture("town.map")));
  CHECK(m.zoom_for(2.6, 42.36) == 15);  // 2.6 m a pixel: zoom 15.4
  CHECK(m.zoom_for(20, 42.36) == 12);   // 12.497
  CHECK(m.zoom_for(1e6, 42.36) == 0);   // clamped to the file's levels
  CHECK(m.zoom_for(0.001, 42.36) == 21);
}

TEST_CASE("mapsforge: the town file reads back as the town") {
  MapsforgeSource m;
  REQUIRE(m.open(fixture("town.map")));
  Collect c;
  m.ways_in(around(mapfix::at(0, 200), 0.004), 2.6, c);
  CHECK(m.stats().errors == 0);
  bool main_st = false, park_with_pond = false, river = false, trail = false;
  for (const Got& w : c.ways) {
    if (w.feature == MapFeature::kPrimary && w.name == "Main St") main_st = true;
    if (w.feature == MapFeature::kPark && w.rings.size() == 2) park_with_pond = true;
    if (w.feature == MapFeature::kWater) river = true;
    if (w.feature == MapFeature::kCycleway && w.name == "River Trail") trail = true;
  }
  CHECK(main_st);
  CHECK(park_with_pond);
  CHECK(river);
  CHECK(trail);
}

TEST_CASE("mapsforge: the town file draws like the town in memory") {
  constexpr int kW = 240, kH = 194;
  MapsforgeSource file;
  REQUIRE(file.open(fixture("town.map")));
  MemoryMapSource mem;
  mapfix::build_town(mem);
  std::vector<std::uint16_t> a(kW * kH), b(kW * kH);
  Canvas565 ca(a.data(), kW, kH), cb(b.data(), kW, kH);
  MapRenderer ra, rb;
  struct View {
    double x, y, mpp;
    float heading;
    bool dark;
  };
  for (const View v :
       {View{0, 200, 2.6, 0, true}, View{420, 380, 2.2, 95, true}, View{0, 40, 2.6, 0, false},
        View{300, -75, 7.0, 0, true}, View{0, 168, 0.8, 0, true}}) {
    const MapCamera cam(mapfix::at(v.x, v.y), v.heading, 1.0 / v.mpp, kW / 2.0, 0.7 * kH);
    ra.render(file, cam, ca, v.dark);
    rb.render(mem, cam, cb, v.dark);
    const int diff = differing(ca, cb);
    INFO("view at " << v.x << "," << v.y << " " << v.mpp << " m/px: " << diff << " pixels differ");
    CHECK(diff <
          kW * kH / 50);  // under 2 %: coordinates are rounded to 0.1 m, ways cut at tile edges
    CHECK(file.stats().errors == 0);
  }
  CHECK(mapfix::write_bmp(std::string(HOG_BUILD_DIR) + "/map_preview_file.bmp", ca));
}

TEST_CASE("mapsforge: a warmed-up read and render does not allocate") {
  MapsforgeSource m;
  REQUIRE(m.open(fixture("town.map")));
  std::vector<std::uint16_t> buf(240 * 194);
  Canvas565 c(buf.data(), 240, 194);
  MapRenderer r;
  const MapCamera cam(mapfix::at(100, 150), 30, 1 / 2.6, 120, 136);
  r.render(m, cam, c, true);
  r.render(m, cam, c, true);
  const std::size_t before = alloc::count();
  r.render(m, cam, c, true);
  CHECK(alloc::count() == before);
}

namespace {

std::vector<char> read_file(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void write_file(const std::string& path, const std::vector<char>& bytes) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

std::string temp_map(const char* name) {
  return (std::filesystem::temp_directory_path() / name).string();
}

}  // namespace

TEST_CASE("mapsforge: a header max zoom of 255 is refused, not looped on") {
  std::vector<char> bytes = read_file(fixture("mapsforge_with_data.map"));
  // Zoom interval 0 (base 5, min 0, max 7) starts at byte 144 of the header.
  REQUIRE(bytes.size() > 147);
  REQUIRE(bytes[144] == 5);
  REQUIRE(bytes[145] == 0);
  REQUIRE(bytes[146] == 7);
  bytes[146] = static_cast<char>(255);
  const std::string path = temp_map("hog_max_zoom_255.map");
  write_file(path, bytes);
  MapsforgeSource m;
  CHECK_FALSE(m.open(path));
  Collect c;
  m.ways_in(around({0.04, 0.04}, 0.04), mpp_for_zoom(6, 0), c);
  CHECK(c.ways.empty());
  std::filesystem::remove(path);
}

TEST_CASE("mapsforge: one bad byte anywhere never makes a read spin") {
  // A half-downloaded or badly copied map must not freeze the unit. Every byte of the file is
  // set to 0xFF in turn (a long varint, so counts and sizes become huge), and each view must
  // still come back quickly. Before the point count was checked, one byte gave 137 million
  // points and a view took seconds.
  const std::vector<char> good = read_file(fixture("mapsforge_single_delta_encoding.map"));
  REQUIRE(good.size() > 1000);
  const std::string path = temp_map("hog_bad_byte.map");
  double worst_ms = 0;
  std::size_t worst_at = 0;
  for (std::size_t i = 0; i < good.size(); ++i) {
    if (good[i] == static_cast<char>(0xFF)) continue;
    std::vector<char> bytes = good;
    bytes[i] = static_cast<char>(0xFF);
    write_file(path, bytes);
    const auto t0 = std::chrono::steady_clock::now();
    MapsforgeSource m;
    if (m.open(path)) {
      for (int zoom : {8, 11, 14}) {
        Collect c;
        m.ways_in(around({-0.05, 0.05}, 0.06), mpp_for_zoom(zoom, 0), c);
      }
    }
    const double ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    if (ms > worst_ms) {
      worst_ms = ms;
      worst_at = i;
    }
  }
  std::filesystem::remove(path);
  INFO("slowest: byte " << worst_at << " took " << worst_ms << " ms");
  CHECK(worst_ms < 100);
}

TEST_CASE("mapsforge: a folder of maps") {
  MapLibrary lib;
  CHECK(lib.open_dir(std::string(HOG_FIXTURE_DIR) + "/maps") >= 6);  // the .xml files are left out
  CHECK(lib.covers(mapfix::at(0, 0)));                                // town.map
  CHECK(lib.covers({45.52, -122.62}));                               // nav_area.map
  CHECK_FALSE(lib.covers({10, 10}));
  Collect c;
  lib.ways_in(around(mapfix::at(0, 200), 0.004), 2.6, c);
  bool main_st = false;
  for (const Got& w : c.ways) main_st = main_st || w.name == "Main St";
  CHECK(main_st);
  CHECK(lib.open_files() <= MapLibrary::kMaxOpen);
  CHECK(lib.open_dir("/no/such/folder") == 0);
  CHECK(lib.size() == 0);
}

TEST_CASE("mapsforge: a folder of many maps keeps only a few files open") {
  // The eMMC mount allows 8 open files for everything, so maps must not hold one each.
  MapLibrary lib;
  REQUIRE(lib.open_dir(std::string(HOG_FIXTURE_DIR) + "/maps") >= 6);
  CHECK(lib.open_files() == 0);  // listing a folder leaves nothing open
  auto main_st_at = [&lib](LatLon p) {
    Collect c;
    lib.ways_in(around(p, 0.004), 2.6, c);
    bool found = false;
    for (const Got& w : c.ways) found = found || w.name == "Main St";
    return found;
  };
  int nav_ways = 0;
  for (int round = 0; round < 3; ++round) {
    // Visit every map in turn, then the town again: the least recently used one is closed.
    for (std::size_t i = 0; i < lib.size(); ++i) {
      const GeoBox& b = lib.bounds(i);
      Collect c;
      lib.ways_in(b, 20, c);
      CHECK(lib.open_files() <= MapLibrary::kMaxOpen);
      if (lib.name(i) == "nav_area.map") nav_ways += static_cast<int>(c.ways.size());
    }
    CHECK(main_st_at(mapfix::at(0, 200)));
    CHECK(lib.open_files() <= MapLibrary::kMaxOpen);
  }
  CHECK(nav_ways > 0);
}

TEST_CASE("mapsforge: decoded tiles are kept, so a redraw reads nothing from the file") {
  MapsforgeSource m;
  REQUIRE(m.open(fixture("nav_area.map")));
  const GeoBox near = around({45.52, -122.62}, 0.002);
  Collect a, b;
  m.ways_in(near, 2.6, a);
  CHECK(m.stats().tiles_read > 0);
  m.ways_in(near, 2.6, b);
  CHECK(m.stats().tiles_read == 0);
  REQUIRE(a.ways.size() == b.ways.size());
  CHECK(!a.ways.empty());
  for (std::size_t i = 0; i < a.ways.size(); ++i) {
    REQUIRE(a.ways[i].pts.size() == b.ways[i].pts.size());
    CHECK(a.ways[i].name == b.ways[i].name);
    for (std::size_t k = 0; k < a.ways[i].pts.size(); ++k) {
      CHECK(a.ways[i].pts[k].lat_deg == b.ways[i].pts[k].lat_deg);
      CHECK(a.ways[i].pts[k].lon_deg == b.ways[i].pts[k].lon_deg);
    }
  }

  // Moving on reads only the sub-tiles not read yet, and never hands a way over twice.
  Collect wide;
  m.ways_in(around({45.52, -122.62}, 0.01), 2.6, wide);
  Collect fresh_wide;
  MapsforgeSource fresh;
  REQUIRE(fresh.open(fixture("nav_area.map")));
  fresh.ways_in(around({45.52, -122.62}, 0.01), 2.6, fresh_wide);
  CHECK(wide.ways.size() == fresh_wide.ways.size());

  m.drop_cache();
  Collect c;
  m.ways_in(near, 2.6, c);
  CHECK(m.stats().tiles_read > 0);
  CHECK(c.ways.size() == a.ways.size());
}

TEST_CASE("mapsforge: a cached tile holds every way drawn at any scale that uses its zoom") {
  // 10 m a pixel uses zoom 13 here, as do scales up to about 19 m. Streets are drawn up to 12 m a
  // pixel, so the tile decoded for zoom 13 must keep them, whichever scale read it first.
  MapsforgeSource m;
  REQUIRE(m.open(fixture("nav_area.map")));
  const GeoBox box{45.50, -122.66, 45.54, -122.58};
  REQUIRE(m.zoom_for(18.0, 45.52) == 13);
  REQUIRE(m.zoom_for(10.0, 45.52) == 13);
  const double streets_mpp = feature_style(MapFeature::kResidential, true).max_m_per_px;
  REQUIRE(streets_mpp > 10.0);
  REQUIRE(streets_mpp < 18.0);
  auto streets = [](const Collect& c) {
    int n = 0;
    for (const Got& g : c.ways) n += g.feature == MapFeature::kResidential;
    return n;
  };
  Collect out, in;
  m.ways_in(box, 18.0, out);
  m.ways_in(box, 10.0, in);
  CHECK(m.stats().tiles_read == 0);
  CHECK(streets(in) > 0);
  MapsforgeSource fresh;
  REQUIRE(fresh.open(fixture("nav_area.map")));
  Collect f;
  fresh.ways_in(box, 10.0, f);
  CHECK(streets(in) == streets(f));
}

TEST_CASE("mapsforge: the tile cache stays within its budget") {
  MapsforgeSource m;
  REQUIRE(m.open(fixture("nav_area.map")));
  for (int i = 0; i < 40; ++i) {
    Collect c;
    m.ways_in(around({45.50 + 0.002 * i, -122.64 + 0.002 * i}, 0.003), 1.2, c);
    m.ways_in(around({45.50 + 0.002 * i, -122.64 + 0.002 * i}, 0.02), 8.0, c);
  }
  CHECK(m.cache_bytes() <= MapsforgeSource::kCacheBytes + 256 * 1024);
  CHECK(m.cached_tiles() <= MapsforgeSource::kMaxTiles);
}

namespace {
std::size_t g_map_blocks = 0;
}

TEST_CASE("mapsforge: decoded tiles use the map memory (PSRAM on the device)") {
  g_map_blocks = 0;
  set_map_memory({[](std::size_t n) {
                    ++g_map_blocks;
                    return std::malloc(n);
                  },
                  [](void* p) { std::free(p); }});
  {
    MapsforgeSource m;
    REQUIRE(m.open(fixture("nav_area.map")));
    Collect c;
    m.ways_in(around({45.52, -122.62}, 0.002), 2.6, c);
    CHECK(!c.ways.empty());
  }
  CHECK(g_map_blocks > 0);
  set_map_memory({});
}
