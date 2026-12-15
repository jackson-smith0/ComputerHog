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

}  // namespace

std::size_t MapLibrary::open_dir(const std::string& dir) {
  maps_.clear();
  names_.clear();
  std::vector<std::string> files;
  if (DIR* d = opendir(dir.c_str())) {
    while (const dirent* e = readdir(d)) {
      if (is_map_file(e->d_name)) files.emplace_back(e->d_name);
    }
    closedir(d);
  }
  std::sort(files.begin(), files.end());
  for (const std::string& f : files) {
    auto m = std::make_unique<MapsforgeSource>();
    if (!m->open(dir + "/" + f)) continue;
    maps_.push_back(std::move(m));
    names_.push_back(f);
  }
  return maps_.size();
}

bool MapLibrary::covers(LatLon p) const {
  return std::any_of(maps_.begin(), maps_.end(), [&](const auto& m) { return m->contains(p); });
}

void MapLibrary::ways_in(const GeoBox& box, double m_per_px, MapWayVisitor& v) {
  for (const auto& m : maps_) {
    if (m->bounds().intersects(box)) m->ways_in(box, m_per_px, v);
  }
}

}  // namespace hog
