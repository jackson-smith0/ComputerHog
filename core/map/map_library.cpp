#include "core/map/map_library.hpp"

#include <dirent.h>

#include <algorithm>
#include <cctype>

namespace hog {
namespace {

bool is_map_file(const std::string& n) {
  if (n.size() < 5 || n[0] == '.') return false;
  std::string ext = n.substr(n.size() - 4);
  std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return std::tolower(c); });
  return ext == ".map";
}

bool inside(const GeoBox& b, LatLon p) {
  return p.lat_deg >= b.min_lat && p.lat_deg <= b.max_lat && p.lon_deg >= b.min_lon &&
         p.lon_deg <= b.max_lon;
}

}  // namespace

void MapLibrary::close_files() {
  for (Slot& s : slots_) {
    s.src->close();
    s.map = -1;
  }
}

std::size_t MapLibrary::open_dir(const std::string& dir) {
  close_files();
  maps_.clear();
  std::vector<std::string> files;
  if (DIR* d = opendir(dir.c_str())) {
    while (const dirent* e = readdir(d)) {
      if (is_map_file(e->d_name)) files.emplace_back(e->d_name);
    }
    closedir(d);
  }
  std::sort(files.begin(), files.end());
  MapsforgeSource probe;
  for (const std::string& f : files) {
    const std::string path = dir + "/" + f;
    if (!probe.open(path)) continue;
    maps_.push_back({f, path, probe.bounds()});
    probe.close();
  }
  return maps_.size();
}

bool MapLibrary::covers(LatLon p) const {
  return std::any_of(maps_.begin(), maps_.end(), [&](const Map& m) { return inside(m.bounds, p); });
}

std::size_t MapLibrary::open_files() const {
  return static_cast<std::size_t>(
      std::count_if(std::begin(slots_), std::end(slots_), [](const Slot& s) { return s.map >= 0; }));
}

MapsforgeSource* MapLibrary::source_for(int map) {
  for (Slot& s : slots_) {
    if (s.map == map) {
      s.used = uses_;
      return s.src.get();
    }
  }
  Slot* lru = &slots_[0];
  for (Slot& s : slots_) {
    if (s.map < 0) {
      lru = &s;
      break;
    }
    if (s.used < lru->used) lru = &s;
  }
  lru->src->close();
  lru->map = -1;
  if (!lru->src->open(maps_[static_cast<std::size_t>(map)].path)) return nullptr;
  lru->map = map;
  lru->used = uses_;
  return lru->src.get();
}

void MapLibrary::drop_cache() {
  for (Slot& s : slots_) s.src->drop_cache();
}

void MapLibrary::ways_in(const GeoBox& box, double m_per_px, MapWayVisitor& v) {
  ++uses_;
  for (std::size_t i = 0; i < maps_.size(); ++i) {
    if (!maps_[i].bounds.intersects(box)) continue;
    if (MapsforgeSource* src = source_for(static_cast<int>(i))) src->ways_in(box, m_per_px, v);
  }
}

}  // namespace hog
