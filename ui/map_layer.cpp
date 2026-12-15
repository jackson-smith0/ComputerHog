#include "ui/map_layer.hpp"

#include <chrono>
#include <cmath>

#include "core/map/map_camera.hpp"
#include "core/map/raster.hpp"

namespace hog {
namespace {

MapSource* g_source = nullptr;
MapRenderLog g_log = nullptr;

// Redraw after this much movement or turning; the margin hides the edge until then.
constexpr float kMaxShiftPx = 12;
constexpr float kMaxTurnDeg = 3;

}  // namespace

void set_map_source(MapSource* src) { g_source = src; }
MapSource* map_source() { return g_source; }
void set_map_render_log(MapRenderLog log) { g_log = log; }

MapLayer::MapLayer(lv_obj_t* parent, int w, int h)
    : canvas_(lv_canvas_create(parent)),
      w_(w + 2 * kMarginPx),
      h_(h + 2 * kMarginPx),
      px_(static_cast<std::size_t>(w_) * static_cast<std::size_t>(h_), 0) {
  lv_canvas_set_buffer(canvas_, px_.data(), w_, h_, LV_COLOR_FORMAT_RGB565);
  lv_obj_set_clickable(canvas_, false);
  lv_obj_set_pos(canvas_, -kMarginPx, -kMarginPx);
  lv_obj_set_hidden(canvas_, true);
}

void MapLayer::hide() { lv_obj_set_hidden(canvas_, true); }

bool MapLayer::show(LatLon rider, float heading_deg, double px_per_m, double cx, double cy, bool dark) {
  if (g_source == nullptr) {
    hide();
    return false;
  }
  const MapFrame now{rider, heading_deg, px_per_m, dark};
  const MapReuse reuse = map_reuse(drawn_, now, cx, cy, kMaxShiftPx, kMaxTurnDeg);
  if (reuse.redraw) {
    Canvas565 canvas(px_.data(), w_, h_);
    const MapCamera cam(rider, heading_deg, px_per_m, cx + kMarginPx, cy + kMarginPx);
    const auto t0 = std::chrono::steady_clock::now();
    const MapRenderStats st = renderer_.render(*g_source, cam, canvas, dark);
    if (g_log) {
      const auto us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0);
      g_log(st, static_cast<std::uint32_t>(us.count()));
    }
    ++renders_;
    drawn_ = now;
    lv_obj_set_pos(canvas_, -kMarginPx, -kMarginPx);
    lv_obj_invalidate(canvas_);
    empty_ = st.drawn == 0;
  } else {
    lv_obj_set_pos(canvas_, static_cast<int32_t>(std::lround(reuse.dx)) - kMarginPx,
                   static_cast<int32_t>(std::lround(reuse.dy)) - kMarginPx);
  }
  if (empty_) {
    hide();
    return false;
  }
  lv_obj_set_hidden(canvas_, false);
  return true;
}

}  // namespace hog
