#include "ui/map_layer.hpp"

#include <chrono>
#include <cmath>
#include <thread>

#include "core/map/map_camera.hpp"
#include "core/map/raster.hpp"

namespace hog {
namespace {

MapSource* g_source = nullptr;
MapRenderLog g_log = nullptr;
MapWorker* g_worker = nullptr;
// One drawing at a time over all layers: they share the map source.
std::atomic<bool> g_drawing{false};

// Redraw after this much movement or turning; the margin hides the edge until then. With a
// worker the redraw starts sooner, so it is ready before the rider reaches the margin.
constexpr float kMaxShiftPx = 12;
constexpr float kStartShiftPx = 8;
constexpr float kMaxTurnDeg = 3;
constexpr std::uint32_t kPollMs = 30;  // how soon a finished drawing reaches the screen

}  // namespace

void set_map_source(MapSource* src) { g_source = src; }
MapSource* map_source() { return g_source; }
void set_map_render_log(MapRenderLog log) { g_log = log; }
void set_map_worker(MapWorker* worker) { g_worker = worker; }

void map_wait_idle() {
  while (g_drawing.load(std::memory_order_acquire)) std::this_thread::sleep_for(std::chrono::milliseconds(2));
}

MapLayer::MapLayer(lv_obj_t* parent, int w, int h)
    : canvas_(lv_canvas_create(parent)), w_(w + 2 * kMarginPx), h_(h + 2 * kMarginPx) {
  px_[0].assign(static_cast<std::size_t>(w_) * static_cast<std::size_t>(h_), 0);
  lv_canvas_set_buffer(canvas_, px_[0].data(), w_, h_, LV_COLOR_FORMAT_RGB565);
  lv_obj_set_clickable(canvas_, false);
  lv_obj_set_pos(canvas_, -kMarginPx, -kMarginPx);
  lv_obj_set_hidden(canvas_, true);
  lv_obj_null_on_delete(&canvas_);  // deleted with its parent: canvas_ becomes null
}

MapLayer::~MapLayer() {
  while (busy_.load(std::memory_order_acquire)) std::this_thread::sleep_for(std::chrono::milliseconds(2));
  if (timer_) lv_timer_delete(timer_);
  // The canvas shows our buffer, so it goes too, unless its parent already took it along. The
  // image cache is keyed by the canvas's buffer header, which a later canvas may reuse.
  if (canvas_) {
    lv_canvas_set_buffer(canvas_, px_[front_].data(), w_, h_, LV_COLOR_FORMAT_RGB565);  // drops it
    lv_obj_delete(canvas_);
  }
}

void MapLayer::hide() {
  lv_obj_set_hidden(canvas_, true);
  if (credit_) lv_obj_set_hidden(credit_, true);
  visible_ = false;
}

void MapLayer::render_into(std::uint16_t* px, Job& job) {
  Canvas565 canvas(px, w_, h_);
  const MapCamera cam(job.frame.center, job.frame.heading_deg, job.frame.px_per_m, job.cx + kMarginPx,
                      job.cy + kMarginPx);
  const auto t0 = std::chrono::steady_clock::now();
  job.stats = renderer_.render(*g_source, cam, canvas, job.frame.dark);
  job.us = static_cast<std::uint32_t>(
      std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count());
}

void MapLayer::run_job(void* self) {
  auto* l = static_cast<MapLayer*>(self);
  l->render_into(l->px_[1 - l->front_].data(), l->job_);
  l->done_.store(true, std::memory_order_release);
  g_drawing.store(false, std::memory_order_release);
  l->busy_.store(false, std::memory_order_release);
}

void MapLayer::start_job(const MapFrame& now, double cx, double cy) {
  bool expected = false;
  if (!g_drawing.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) return;
  std::vector<std::uint16_t>& back = px_[1 - front_];
  if (back.empty()) back.assign(px_[front_].size(), 0);
  job_ = Job{now, cx, cy, {}, 0};
  done_.store(false, std::memory_order_relaxed);
  busy_.store(true, std::memory_order_release);
  if (!timer_) timer_ = lv_timer_create(&MapLayer::on_timer, kPollMs, this);
  if (!g_worker->run(&MapLayer::run_job, this)) {
    busy_.store(false, std::memory_order_release);
    g_drawing.store(false, std::memory_order_release);
  }
}

void MapLayer::on_timer(lv_timer_t* t) {
  auto* l = static_cast<MapLayer*>(lv_timer_get_user_data(t));
  if (l->canvas_ == nullptr) return;  // its screen is gone; the layer follows soon
  if (l->take_result() && l->last_) l->place(*l->last_, l->last_cx_, l->last_cy_);
}

bool MapLayer::take_result() {
  if (!done_.load(std::memory_order_acquire) || busy_.load(std::memory_order_acquire)) return false;
  done_.store(false, std::memory_order_relaxed);
  front_ = 1 - front_;
  lv_canvas_set_buffer(canvas_, px_[front_].data(), w_, h_, LV_COLOR_FORMAT_RGB565);
  if (g_log) g_log(job_.stats, job_.us);
  ++renders_;
  drawn_ = job_.frame;
  empty_ = job_.stats.drawn == 0;
  lv_obj_invalidate(canvas_);
  return true;
}

// Moves the image on screen with the rider. An image drawn for another scale or theme is not
// shown; one drawn for an older heading is, until the new one is ready.
void MapLayer::place(const MapFrame& now, double cx, double cy) {
  if (!drawn_ || empty_) {
    hide();
    return;
  }
  const MapReuse r = map_reuse(drawn_, now, cx, cy, 1e9f, 360.0f);
  if (r.redraw) {
    hide();
    return;
  }
  lv_obj_set_pos(canvas_, static_cast<int32_t>(std::lround(r.dx)) - kMarginPx,
                 static_cast<int32_t>(std::lround(r.dy)) - kMarginPx);
  lv_obj_set_hidden(canvas_, false);
  if (credit_) lv_obj_set_hidden(credit_, false);
  visible_ = true;
}

bool MapLayer::show(LatLon rider, float heading_deg, double px_per_m, double cx, double cy, bool dark) {
  if (g_source == nullptr) {
    hide();
    return false;
  }
  const MapFrame now{rider, heading_deg, px_per_m, dark};
  last_ = now;
  last_cx_ = cx;
  last_cy_ = cy;
  if (g_worker) {
    take_result();
    if (!busy_.load(std::memory_order_acquire) &&
        map_reuse(drawn_, now, cx, cy, kStartShiftPx, kMaxTurnDeg).redraw)
      start_job(now, cx, cy);
    place(now, cx, cy);
    return visible_;
  }
  if (map_reuse(drawn_, now, cx, cy, kMaxShiftPx, kMaxTurnDeg).redraw) {
    job_ = Job{now, cx, cy, {}, 0};
    render_into(px_[front_].data(), job_);
    if (g_log) g_log(job_.stats, job_.us);
    ++renders_;
    drawn_ = now;
    empty_ = job_.stats.drawn == 0;
    lv_obj_invalidate(canvas_);
  }
  place(now, cx, cy);
  return visible_;
}

}  // namespace hog
