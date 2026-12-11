#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>
#include <lvgl.h>

#include <array>
#include <cstdint>

#include "core/ride/ride_engine.hpp"
#include "ui/app.hpp"
#include "ui/field_view.hpp"
#include "ui/layout.hpp"

#include <string>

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

TEST_CASE("a value wider than its cell steps down a font size instead of clipping") {
  lv_obj_t* screen = lv_obj_create(nullptr);
  const hog::CellRect rect{0, 0, 119, 58, hog::FieldId::kMovingTime};
  hog::FieldView view{screen, rect};
  hog::FormattedField f;
  f.label = "TIME";
  f.value = "10:04:12";
  view.set(f, hog::palette(hog::ThemeMode::kLight));
  lv_obj_update_layout(screen);
  lv_obj_t* cell = lv_obj_get_child(screen, 0);
  lv_obj_t* value = lv_obj_get_child(cell, 3);
  CHECK(std::string(lv_label_get_text(value)) == "10:04:12");
  CHECK(lv_obj_get_width(value) <= rect.w - 12);

  // Back to a short value: the original size returns.
  const lv_font_t* small = lv_obj_get_style_text_font(value, LV_PART_MAIN);
  f.value = "5:00";
  view.set(f, hog::palette(hog::ThemeMode::kLight));
  CHECK(lv_obj_get_style_text_font(value, LV_PART_MAIN)->line_height > small->line_height);
  lv_obj_delete(screen);
}

TEST_CASE("app shows custom pages") {
  hog::RideEngine engine{hog::UserProfile{}};
  auto page = hog::make_page("BIG", "full", {hog::FieldId::kSpeed});
  REQUIRE(page.has_value());
  hog::App app{engine, hog::ThemeMode::kDark, 0, {*page}};
  app.refresh();
  lv_refr_now(nullptr);
  CHECK(app.ride_screen().page_index() == 0);
  app.handle({hog::Key::kPower, hog::Press::kShort}, 0);  // one page: stays put
  CHECK(app.ride_screen().page_index() == 0);
  lv_refr_now(nullptr);
}

TEST_CASE("in a tall cell the value is centred below the label, not pinned to the bottom") {
  lv_obj_t* screen = lv_obj_create(nullptr);
  const hog::CellRect rect{0, 0, 240, 300, hog::FieldId::kSpeed};
  hog::FieldView view{screen, rect};
  hog::FormattedField f;
  f.label = "SPEED";
  f.value = "18.0";
  view.set(f, hog::palette(hog::ThemeMode::kLight));
  lv_obj_update_layout(screen);
  lv_obj_t* value = lv_obj_get_child(lv_obj_get_child(screen, 0), 3);
  const lv_font_t* font = lv_obj_get_style_text_font(value, LV_PART_MAIN);
  const int baseline = lv_obj_get_y(value) + font->line_height - font->base_line;
  const int digit_h = hog::digit_height(96);
  const int digit_mid = baseline - digit_h / 2;
  CHECK(digit_mid > 22 + (300 - 28) / 2 - 8);
  CHECK(digit_mid < 22 + (300 - 28) / 2 + 8);
  lv_obj_delete(screen);
}

TEST_CASE("the state chip sits in the status bar and replaces the page dots") {
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kLight};  // Idle: PRESS START
  lv_obj_t* root = app.ride_screen().root();
  lv_obj_update_layout(root);
  lv_obj_t* chip = lv_obj_get_child(root, -1);
  lv_obj_t* dots = lv_obj_get_child(root, -2);
  CHECK(std::string(lv_label_get_text(chip)) == "PRESS START");
  CHECK_FALSE(lv_obj_is_hidden(chip));
  CHECK(lv_obj_get_y(chip) >= 0);
  CHECK(lv_obj_get_y(chip) + lv_obj_get_height(chip) <= hog::kStatusBarH);
  CHECK(lv_obj_is_hidden(dots));

  app.handle({hog::Key::kStart, hog::Press::kShort}, 0);  // Running: dots back, chip gone
  CHECK(lv_obj_is_hidden(chip));
  CHECK_FALSE(lv_obj_is_hidden(dots));
}

TEST_CASE("the Lap button closes a lap during a ride only") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark};
  app.handle({hog::Key::kLap, hog::Press::kShort}, 0);  // idle: page change, no lap
  CHECK(engine.laps().empty());
  app.handle({hog::Key::kStart, hog::Press::kShort}, 0);
  engine.tick(1000);
  app.handle({hog::Key::kLap, hog::Press::kShort}, 1000);
  CHECK(engine.laps().size() == 1);
  CHECK(engine.snapshot().lap_number == 2);
}
