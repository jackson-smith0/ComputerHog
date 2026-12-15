#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/map/map_feature.hpp"
#include "core/util/geo.hpp"

// Where map ways come from: a map file reader on the device, an in-memory map in tests and
// the simulator.
namespace hog {

struct GeoBox {
  double min_lat = 0, min_lon = 0, max_lat = 0, max_lon = 0;
  bool intersects(const GeoBox& o) const {
    return min_lat <= o.max_lat && o.min_lat <= max_lat && min_lon <= o.max_lon &&
           o.min_lon <= max_lon;
  }
};

// One way as the source hands it over. Valid only during the callback.
struct MapWay {
  MapFeature feature = MapFeature::kNone;
  std::string_view name;
  // The points, in one of two forms: `pts` in degrees, or `e6` as latitude, longitude pairs in
  // microdegrees (what map files store). The device has no hardware for doubles, so a file
  // source hands over integers and the renderer projects them in float.
  std::span<const LatLon> pts;
  std::span<const std::int32_t> e6;
  std::size_t size() const { return e6.empty() ? pts.size() : e6.size() / 2; }
  LatLon point(std::size_t i) const {
    return e6.empty() ? pts[i] : LatLon{e6[2 * i] / 1e6, e6[2 * i + 1] / 1e6};
  }
  // Points per ring, in order. Empty: one ring holding all of `pts`. For an area the first
  // ring is the outline and the rest are holes; for a line each ring is drawn on its own.
  std::span<const std::uint32_t> rings;
};

class MapWayVisitor {
 public:
  virtual void way(const MapWay& w) = 0;

 protected:
  ~MapWayVisitor() = default;
};

class MapSource {
 public:
  // Calls `v` for every way that may touch `box` (extra ones are fine). `m_per_px` lets a source
  // pick a coarser level of detail when zoomed out.
  virtual void ways_in(const GeoBox& box, double m_per_px, MapWayVisitor& v) = 0;
  // Forgets anything kept in memory from earlier reads (for timing a cold read).
  virtual void drop_cache() {}

 protected:
  ~MapSource() = default;
};

// A map held in memory, for tests and the simulator.
class MemoryMapSource final : public MapSource {
 public:
  void add(MapFeature f, std::string name, std::vector<LatLon> pts,
           std::vector<std::uint32_t> rings = {});
  std::size_t size() const { return ways_.size(); }
  void ways_in(const GeoBox& box, double m_per_px, MapWayVisitor& v) override;

 private:
  struct Stored {
    MapFeature feature;
    std::string name;
    std::vector<LatLon> pts;
    std::vector<std::uint32_t> rings;
    GeoBox box;
  };
  std::vector<Stored> ways_;
};

}  // namespace hog
