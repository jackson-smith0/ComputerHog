#pragma once

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "core/map/map_source.hpp"
extern "C" {
#include "core/map/mapsforge/mapfile.h"
}

// A Mapsforge .map file as a MapSource, read with the c606-oss reader (mapsforge/README.md).
// The reader shares one read buffer between all open files: use every MapsforgeSource from one
// task.
namespace hog {

class MapsforgeSource final : public MapSource {
 public:
  MapsforgeSource() = default;
  ~MapsforgeSource();
  MapsforgeSource(const MapsforgeSource&) = delete;
  MapsforgeSource& operator=(const MapsforgeSource&) = delete;

  bool open(const std::string& path);
  void close();
  bool is_open() const { return open_; }
  // The area the map covers.
  GeoBox bounds() const;
  bool contains(LatLon p) const;

  // Display zoom (Web Mercator, 256 px tiles) whose pixels are closest to `m_per_px` at `lat_deg`,
  // clamped to the zoom levels the file holds.
  int zoom_for(double m_per_px, double lat_deg) const;

  void ways_in(const GeoBox& box, double m_per_px, MapWayVisitor& v) override;

  // Statistics of the last ways_in().
  struct Stats {
    std::uint32_t tiles = 0, ways = 0, duplicates = 0, errors = 0;
  };
  const Stats& stats() const { return stats_; }

 private:
  static bool filter(const std::uint16_t* tags, int ntags, void* ctx);
  static void on_way(const mapfile_way_t* w, void* ctx);
  MapFeature feature_of(const std::uint16_t* tags, int ntags) const;
  void emit_water_tile(std::uint32_t btx, std::uint32_t bty, int base_zoom, MapWayVisitor& v);

  mapfile_t mf_{};
  bool open_ = false;
  // Per way tag index: the feature that tag alone gives, and whether it is bicycle=designated.
  std::vector<MapFeature> tag_feature_;
  std::vector<std::uint8_t> tag_bike_;
  // Blocks of the way being collected.
  std::vector<LatLon> pts_;
  std::vector<std::uint32_t> rings_;
  // Ways that are not clipped at tile edges are stored in every base tile they touch: a hash
  // of each way handed over, so the copies in neighbouring tiles are dropped (open addressing,
  // 0 = empty).
  bool seen_before(std::uint64_t h);
  std::vector<std::uint64_t> seen_;
  std::size_t seen_count_ = 0;
  MapWayVisitor* visitor_ = nullptr;
  Stats stats_;
};

}  // namespace hog
