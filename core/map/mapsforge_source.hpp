#pragma once

#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "core/map/map_memory.hpp"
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
  void drop_cache() override { tiles_.clear(); }
  // Decoded tiles are kept up to this many bytes (in PSRAM on the device), so redraws while
  // riding through the same tiles read nothing from the card.
  static constexpr std::size_t kCacheBytes = 1536 * 1024;
  // At most this many tiles, however small (each also takes a little internal RAM).
  static constexpr std::size_t kMaxTiles = 96;
  std::size_t cache_bytes() const;
  std::size_t cached_tiles() const { return tiles_.size(); }

  // Statistics of the last ways_in().
  struct Stats {
    std::uint32_t tiles = 0, ways = 0, duplicates = 0, errors = 0, outside = 0;
    std::uint32_t tiles_read = 0;  // tiles (or parts of them) read from the file, not the cache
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
  // A base tile as decoded at one zoom: every way the tag filter keeps, in the sub-tiles read
  // so far, with its bounds and hash.
  struct CachedWay {
    MapFeature feature;
    std::uint32_t e6_at, n_pts, ring_at, n_rings, name_at, name_len;
    std::int32_t lat_lo, lat_hi, lon_lo, lon_hi;
    std::uint64_t hash;
  };
  struct Tile {
    std::uint32_t btx = 0, bty = 0;
    int zoom = 0;
    std::uint16_t done = 0;  // sub-tiles read
    bool water = false;
    std::uint64_t used = 0;
    // In MapAllocator memory (PSRAM on the device).
    std::vector<CachedWay, MapAllocator<CachedWay>> ways;
    std::vector<std::int32_t, MapAllocator<std::int32_t>> e6;  // latitude, longitude pairs, microdegrees
    std::vector<std::uint32_t, MapAllocator<std::uint32_t>> rings;
    MapString names;
    std::size_t bytes() const {
      return sizeof(Tile) + ways.capacity() * sizeof(CachedWay) + e6.capacity() * 4 +
             rings.capacity() * 4 + names.capacity();
    }
  };
  Tile& tile(std::uint32_t btx, std::uint32_t bty, int zoom);
  std::vector<std::unique_ptr<Tile>> tiles_;
  std::uint64_t uses_ = 0;
  Tile* filling_ = nullptr;          // the tile on_way() adds to
  std::uint32_t first_ring_ = 0;     // where the way being read starts in filling_
  std::uint32_t first_e6_ = 0;
  std::int32_t lat_lo_ = 0, lat_hi_ = 0, lon_lo_ = 0, lon_hi_ = 0;  // of the way being read
  std::vector<LatLon> pts_;          // the all-sea square
  // The scale the tag filter keeps ways for: the most zoomed out the current zoom is used at.
  double m_per_px_ = 0;
  // Ways that are not clipped at tile edges are stored in every base tile they touch: a hash
  // of each way handed over, so the copies in neighbouring tiles are dropped (open addressing,
  // 0 = empty).
  bool seen_before(std::uint64_t h);
  std::vector<std::uint64_t> seen_;
  std::size_t seen_count_ = 0;
  Stats stats_;
};

}  // namespace hog
