#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>
#include <lvgl.h>

#include <array>
#include <cstdint>

#include "core/ride/ride_engine.hpp"
#include "ui/app.hpp"

namespace {

void flush_noop(lv_display_t* disp, const lv_area_t*, std::uint8_t*) { lv_display_flush_ready(disp); }

lv_display_t* make_display() {
  static std::array<std::uint8_t, 240 * 40 * 2> buf;
  lv_init();
  lv_display_t* disp = lv_display_create(240, 320);
  lv_display_set_buffers(disp, buf.data(), nullptr, buf.size(), LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(disp, flush_noop);
  return disp;
}

}  // namespace

TEST_CASE("app builds and renders the first page") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark};
  app.refresh();
  lv_refr_now(nullptr);
  CHECK(app.ride_screen().page_index() == 0);
  CHECK(app.theme() == hog::ThemeMode::kDark);

  app.handle({hog::Key::kPower, hog::Press::kShort}, 0);
  CHECK(app.ride_screen().page_index() == 1);
  app.handle({hog::Key::kLap, hog::Press::kShort}, 0);  // Idle: previous page
  CHECK(app.ride_screen().page_index() == 0);
  app.handle({hog::Key::kLap, hog::Press::kShort}, 0);  // wraps to the last page
  CHECK(app.ride_screen().page_index() == 3);

  app.handle({hog::Key::kLap, hog::Press::kLong}, 0);
  CHECK(app.theme() == hog::ThemeMode::kLight);

  app.handle({hog::Key::kStart, hog::Press::kShort}, 0);
  CHECK(engine.snapshot().state == hog::RideTimer::State::kRunning);
  app.handle({hog::Key::kStart, hog::Press::kShort}, 1000);
  CHECK(engine.snapshot().state == hog::RideTimer::State::kPaused);
  app.handle({hog::Key::kStart, hog::Press::kShort}, 2000);
  CHECK(engine.snapshot().state == hog::RideTimer::State::kRunning);
  app.handle({hog::Key::kStart, hog::Press::kLong}, 3000);
  CHECK(engine.snapshot().state == hog::RideTimer::State::kStopped);
  lv_refr_now(nullptr);
}
