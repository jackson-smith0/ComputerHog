#pragma once

#include <lvgl.h>

#include <cstdint>
#include <optional>
#include <vector>

#include "core/map/map_renderer.hpp"
#include "core/map/map_reuse.hpp"
#include "core/map/map_source.hpp"

// The street map under the route line: a canvas a little larger than the view, drawn by
// MapRenderer and moved with the rider between redraws (map_reuse.hpp).
namespace hog {

// The maps every map page draws from; null (the default) draws no streets.
void set_map_source(MapSource* src);
MapSource* map_source();

// Called after every street redraw with its statistics and how long it took, so the device can
// log draw times. Null (the default) logs nothing.
using MapRenderLog = void (*)(const MapRenderStats& stats, std::uint32_t us);
void set_map_render_log(MapRenderLog log);

class MapLayer {
 public:
  // A w x h layer inside `parent`, which must clip its children.
  MapLayer(lv_obj_t* parent, int w, int h);
  MapLayer(const MapLayer&) = delete;
  MapLayer& operator=(const MapLayer&) = delete;

  // Shows the streets with `rider` at (cx, cy), `heading_deg` up. Returns false (and hides
  // the layer) when there is no map source or nothing to draw.
  bool show(LatLon rider, float heading_deg, double px_per_m, double cx, double cy, bool dark);
  void hide();
  // How many times the streets were drawn, for tests.
  std::uint32_t renders() const { return renders_; }

 private:
  static constexpr int kMarginPx = 16;
  lv_obj_t* canvas_;
  int w_, h_;
  std::vector<std::uint16_t> px_;
  MapRenderer renderer_;
  std::optional<MapFrame> drawn_;
  bool empty_ = true;  // the last drawing had no streets in it
  std::uint32_t renders_ = 0;
};

}  // namespace hog
