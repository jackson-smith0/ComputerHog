#pragma once

#include <cstdint>
#include <vector>

#include "core/map/map_camera.hpp"
#include "core/map/map_source.hpp"
#include "core/map/raster.hpp"

// Draws the streets around a point into an RGB565 canvas: areas, water, roads and paths in
// the map style (map_style.hpp), back to front. The route line, rider and labels are drawn on
// top by the UI. Ways are collected first (the source may hand them over in any order) and
// then drawn pass by pass; the buffers are kept, so after the first few renders a render does
// not allocate.
namespace hog {

struct MapRenderStats {
  std::uint32_t ways = 0;    // handed over by the source
  std::uint32_t drawn = 0;   // kept and drawn
  std::uint32_t points = 0;  // projected points
};

class MapRenderer {
 public:
  MapRenderStats render(MapSource& src, const MapCamera& cam, Canvas565& canvas, bool dark);

 private:
  struct Way {
    MapFeature feature;
    std::uint32_t first_pt, n_pts;
    std::uint32_t first_ring, n_rings;  // n_rings 0: one ring of all points
  };
  class Collector;

  std::vector<MapPoint> pts_;
  std::vector<std::uint32_t> rings_;
  std::vector<Way> ways_;
};

}  // namespace hog
