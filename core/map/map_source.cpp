#include "core/map/map_source.hpp"

#include <algorithm>
#include <utility>

namespace hog {

void MemoryMapSource::add(MapFeature f, std::string name, std::vector<LatLon> pts,
                          std::vector<std::uint32_t> rings) {
  if (pts.empty()) return;
  GeoBox b{pts[0].lat_deg, pts[0].lon_deg, pts[0].lat_deg, pts[0].lon_deg};
  for (const LatLon& p : pts) {
    b.min_lat = std::min(b.min_lat, p.lat_deg);
    b.max_lat = std::max(b.max_lat, p.lat_deg);
    b.min_lon = std::min(b.min_lon, p.lon_deg);
    b.max_lon = std::max(b.max_lon, p.lon_deg);
  }
  ways_.push_back({f, std::move(name), std::move(pts), std::move(rings), b});
}

void MemoryMapSource::ways_in(const GeoBox& box, double /*m_per_px*/, MapWayVisitor& v) {
  for (const Stored& s : ways_) {
    if (!s.box.intersects(box)) continue;
    MapWay w;
    w.feature = s.feature;
    w.name = s.name;
    w.pts = s.pts;
    w.rings = s.rings;
    v.way(w);
  }
}

}  // namespace hog
