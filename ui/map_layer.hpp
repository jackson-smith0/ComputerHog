#pragma once

#include <lvgl.h>

#include <atomic>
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

// Draws the streets on another task, so a slow drawing never holds up the screen and keys.
// Without one (the default, and in tests) they are drawn in place.
class MapWorker {
 public:
  virtual ~MapWorker() = default;
  // Runs job(ctx) once, soon, on another task. False if it cannot; the drawing is tried again
  // on the next update.
  virtual bool run(void (*job)(void* ctx), void* ctx) = 0;
};
void set_map_worker(MapWorker* worker);
// Waits until no street drawing is running. Call with the UI lock held (so none can start)
// before the map files are closed.
void map_wait_idle();

class MapLayer {
 public:
  // A w x h layer inside `parent`, which must clip its children.
  MapLayer(lv_obj_t* parent, int w, int h);
  MapLayer(const MapLayer&) = delete;
  MapLayer& operator=(const MapLayer&) = delete;
  ~MapLayer();

  // Shows the streets with `rider` at (cx, cy), `heading_deg` up. Returns false (and hides
  // the layer) when there is no map source or nothing to draw.
  bool show(LatLon rider, float heading_deg, double px_per_m, double cx, double cy, bool dark);
  void hide();
  // An object shown only while the streets are (the map data credit).
  void set_credit(lv_obj_t* credit) { credit_ = credit; }
  // How many times the streets were drawn, for tests.
  std::uint32_t renders() const { return renders_; }

 private:
  static constexpr int kMarginPx = 16;
  struct Job {
    MapFrame frame;
    double cx, cy;
    MapRenderStats stats;
    std::uint32_t us;
  };
  void render_into(std::uint16_t* px, Job& job);
  void start_job(const MapFrame& now, double cx, double cy);
  static void run_job(void* self);
  static void on_timer(lv_timer_t* t);
  // Puts a finished drawing on screen, placed for the last frame shown. False if none.
  bool take_result();
  void place(const MapFrame& now, double cx, double cy);

  lv_obj_t* canvas_;
  lv_obj_t* credit_ = nullptr;
  lv_timer_t* timer_ = nullptr;
  int w_, h_;
  std::vector<std::uint16_t> px_[2];
  int front_ = 0;  // the buffer the canvas shows; the worker draws into the other one
  MapRenderer renderer_;
  std::optional<MapFrame> drawn_;
  bool empty_ = true;  // the last drawing had no streets in it
  std::uint32_t renders_ = 0;
  // The worker owns job_, the back buffer and renderer_ while busy_ is set.
  std::atomic<bool> busy_{false};
  std::atomic<bool> done_{false};
  Job job_{};
  std::optional<MapFrame> last_;  // the frame most recently asked for
  double last_cx_ = 0, last_cy_ = 0;
  bool visible_ = false;
};

}  // namespace hog
