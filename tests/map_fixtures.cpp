#include "tests/map_fixtures.hpp"

#include <cmath>
#include <cstdint>
#include <fstream>
#include <vector>

#include "core/nav/polyline.hpp"

using hog::LatLon;
using hog::MapFeature;

namespace mapfix {
namespace {

constexpr double kPi = 3.14159265358979;

std::vector<LatLon> line(std::initializer_list<std::pair<double, double>> xy) {
  std::vector<LatLon> out;
  for (const auto& [x, y] : xy) out.push_back(at(x, y));
  return out;
}

bool in_park(double x, double y) {
  return x >= 150 && x <= 450 && y >= 240 && y <= river_y(x) - 45;
}
bool in_curvy(double x, double y) { return x > 300 && x < 900 && y > -900 && y < -330; }

std::vector<LatLon> arc(double cx, double cy, double r, double a0, double a1, int n = 24) {
  std::vector<LatLon> out;
  for (int i = 0; i <= n; ++i) {
    const double a = (a0 + (a1 - a0) * i / n) * kPi / 180;
    out.push_back(at(cx + r * std::cos(a), cy + r * std::sin(a)));
  }
  return out;
}

}  // namespace

LatLon at(double x_m, double y_m) { return hog::LocalFrame(kTownOrigin).to_latlon({x_m, y_m}); }

double river_y(double x) { return 470 + 60 * std::sin(x / 260.0) + 25 * std::sin(x / 97.0); }

void build_town(const AddWay& add) {
  const auto put = [&add](MapFeature f, std::string n, std::vector<LatLon> p,
                          std::vector<std::uint32_t> r = {}) {
    add(f, std::move(n), std::move(p), std::move(r));
  };
  const double ns[] = {-900, -750, -600, -450, -300, -150, 0, 150, 300, 450, 600, 750, 900};
  const double ew[] = {-880, -770, -660, -550, -440, -330, -220, -110,
                       0,    110,  220,  330,  640,  750,  860};

  // River: a water area 55 m wide, outlined by its two banks.
  std::vector<LatLon> river;
  for (double x = -1400; x <= 1400; x += 20) river.push_back(at(x, river_y(x) - 27.5));
  for (double x = 1400; x >= -1400; x -= 20) river.push_back(at(x, river_y(x) + 27.5));
  river.push_back(river.front());
  put(MapFeature::kWater, "Mill River", river);

  // Park with a pond (a hole) in it.
  std::vector<LatLon> park = line({{150, 240},
                                   {450, 240},
                                   {450, river_y(450) - 50},
                                   {300, river_y(300) - 50},
                                   {150, river_y(150) - 50},
                                   {150, 240}});
  const std::vector<LatLon> pond =
      line({{200, 280}, {240, 280}, {240, 310}, {200, 310}, {200, 280}});
  const std::uint32_t outer = static_cast<std::uint32_t>(park.size());
  park.insert(park.end(), pond.begin(), pond.end());
  put(MapFeature::kPark, "Mill Park", park, {outer, static_cast<std::uint32_t>(pond.size())});

  for (double x : ns) {
    const bool major = x == 0 || x == 600;
    for (std::size_t i = 0; i + 1 < std::size(ew); ++i) {
      double lo = ew[i], hi = ew[i + 1];
      const double south = river_y(x) - 45, north = river_y(x) + 45;
      if (!major) {
        if (lo < south && south < hi) hi = south;
        if (lo < north && north < hi) lo = north;
        if (south <= lo && hi <= north) continue;
      }
      if (hi <= lo || in_park(x, (lo + hi) / 2)) continue;
      if (in_curvy(x, (lo + hi) / 2) && !major) continue;
      put(major ? MapFeature::kPrimary : MapFeature::kResidential, x == 0 ? "Main St" : "",
          line({{x, lo}, {x, hi}}));
    }
  }
  for (double y : ew) {
    const bool major = y == -330 || y == -660;
    for (std::size_t i = 0; i + 1 < std::size(ns); ++i) {
      const double a = ns[i], b = ns[i + 1], mid = (a + b) / 2;
      if (y > 0 && y < 600 && river_y(mid) - 45 < y) continue;
      if (in_park(mid, y)) continue;
      if (in_curvy(mid, y) && !major) continue;
      put(major ? MapFeature::kSecondary : MapFeature::kResidential, y == 220 ? "Elm St" : "",
          line({{a, y}, {b, y}}));
    }
  }
  put(MapFeature::kSecondary, "Canal Rd", line({{-1300, -1100}, {-260, river_y(-260) - 45}}));
  put(MapFeature::kResidential, "Crescent Way", arc(450, -620, 150, -80, 80));
  put(MapFeature::kResidential, "Crescent Way", arc(450, -620, 150, 100, 260));
  put(MapFeature::kService, "", line({{600, -560}, {660, -540}, {700, -560}}));
  put(MapFeature::kTrack, "", line({{-1200, 900}, {-900, 1000}, {-600, 980}}));

  std::vector<LatLon> trail;
  for (double x = -1300; x <= 1300; x += 25) trail.push_back(at(x, river_y(x) - 38));
  put(MapFeature::kCycleway, "River Trail", trail);
  put(MapFeature::kCycleway, "",
      line({{300, 220}, {300, 270}, {285, 320}, {305, 370}, {300, river_y(300) - 38}}));
}

void build_town(hog::MemoryMapSource& m) {
  build_town(
      [&m](MapFeature f, std::string n, std::vector<LatLon> p, std::vector<std::uint32_t> r) {
        m.add(f, std::move(n), std::move(p), std::move(r));
      });
}

namespace {

const char* osm_tag(MapFeature f) {
  switch (f) {
    case MapFeature::kPrimary:
      return "highway\" v=\"primary";
    case MapFeature::kSecondary:
      return "highway\" v=\"secondary";
    case MapFeature::kResidential:
      return "highway\" v=\"residential";
    case MapFeature::kService:
      return "highway\" v=\"service";
    case MapFeature::kTrack:
      return "highway\" v=\"track";
    case MapFeature::kCycleway:
      return "highway\" v=\"cycleway";
    case MapFeature::kWater:
      return "natural\" v=\"water";
    case MapFeature::kPark:
      return "leisure\" v=\"park";
    default:
      return nullptr;
  }
}

}  // namespace

bool write_town_osm(const std::string& path) {
  std::ofstream out(path);
  out << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<osm version=\"0.6\">\n";
  const LatLon lo = at(-1500, -1300), hi = at(1500, 1300);
  out.precision(9);
  out << "  <bounds minlat=\"" << lo.lat_deg << "\" minlon=\"" << lo.lon_deg << "\" maxlat=\""
      << hi.lat_deg << "\" maxlon=\"" << hi.lon_deg << "\"/>\n";
  std::string ways, rels;
  long id = 1;
  const char* stamp = " version=\"1\" timestamp=\"2026-12-15T00:00:00Z\"";
  // One OSM way per ring; nodes are written as they come (closed rings reuse their first node).
  auto ring_way = [&](const std::vector<LatLon>& p, std::size_t from, std::size_t n,
                      const std::string& tags) {
    std::vector<long> ids;
    for (std::size_t i = 0; i < n; ++i) {
      const bool closes = i + 1 == n && n > 2 && p[from].lat_deg == p[from + i].lat_deg &&
                          p[from].lon_deg == p[from + i].lon_deg;
      if (closes) {
        ids.push_back(ids.front());
        continue;
      }
      out << "  <node id=\"" << id << "\" lat=\"" << p[from + i].lat_deg << "\" lon=\""
          << p[from + i].lon_deg << "\"" << stamp << "/>\n";
      ids.push_back(id++);
    }
    const long wid = id++;
    ways += "  <way id=\"" + std::to_string(wid) + "\"" + stamp + ">\n";
    for (long n2 : ids) ways += "    <nd ref=\"" + std::to_string(n2) + "\"/>\n";
    ways += tags + "  </way>\n";
    return wid;
  };
  build_town(
      [&](MapFeature f, std::string name, std::vector<LatLon> p, std::vector<std::uint32_t> rings) {
        const char* tag = osm_tag(f);
        if (!tag) return;
        std::string tags = "    <tag k=\"" + std::string(tag) + "\"/>\n";
        if (!name.empty()) tags += "    <tag k=\"name\" v=\"" + name + "\"/>\n";
        if (rings.size() <= 1) {
          ring_way(p, 0, p.size(), tags);
          return;
        }
        // Outline plus holes: a multipolygon relation over untagged ring ways.
        std::string members;
        std::size_t from = 0;
        for (std::size_t r = 0; r < rings.size(); ++r) {
          const long w = ring_way(p, from, rings[r], "");
          members += "    <member type=\"way\" ref=\"" + std::to_string(w) + "\" role=\"" +
                     (r == 0 ? "outer" : "inner") + "\"/>\n";
          from += rings[r];
        }
        rels += "  <relation id=\"" + std::to_string(id++) + "\"" + stamp + ">\n" + members +
                "    <tag k=\"type\" v=\"multipolygon\"/>\n" + tags + "  </relation>\n";
      });
  out << ways << rels << "</osm>\n";
  return static_cast<bool>(out);
}

bool write_bmp(const std::string& path, const hog::Canvas565& c) {
  const int w = c.width(), h = c.height();
  const int row = (w * 3 + 3) & ~3;
  const std::uint32_t size = 54 + static_cast<std::uint32_t>(row * h);
  std::vector<std::uint8_t> b(size, 0);
  auto put32 = [&](int at, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) b[at + i] = static_cast<std::uint8_t>(v >> (8 * i));
  };
  b[0] = 'B';
  b[1] = 'M';
  put32(2, size);
  put32(10, 54);
  put32(14, 40);
  put32(18, static_cast<std::uint32_t>(w));
  put32(22, static_cast<std::uint32_t>(h));
  b[26] = 1;
  b[28] = 24;
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      const std::uint16_t p = c.at(x, h - 1 - y);
      std::uint8_t* d = &b[54 + y * row + x * 3];
      d[0] = static_cast<std::uint8_t>((p & 0x1F) << 3);
      d[1] = static_cast<std::uint8_t>(((p >> 5) & 0x3F) << 2);
      d[2] = static_cast<std::uint8_t>((p >> 11) << 3);
    }
  }
  std::ofstream out(path, std::ios::binary);
  out.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
  return static_cast<bool>(out);
}

}  // namespace mapfix
