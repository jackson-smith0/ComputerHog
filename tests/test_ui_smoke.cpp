#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>
#include <lvgl.h>

#include <array>
#include <cstdint>

#include "core/record/recorder.hpp"
#include "core/ride/ride_engine.hpp"
#include "hal/mem_storage.hpp"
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
  app.handle({hog::Key::kStart, hog::Press::kLong}, 3000);  // opens the save prompt
  CHECK(app.mode() == hog::AppMode::kEndPrompt);
  CHECK(engine.snapshot().state == hog::RideTimer::State::kPaused);
  lv_refr_now(nullptr);
  app.handle({hog::Key::kStart, hog::Press::kShort}, 3000);  // "Save ride" is highlighted first
  CHECK(app.mode() == hog::AppMode::kSummary);
  CHECK(engine.snapshot().state == hog::RideTimer::State::kStopped);
  lv_refr_now(nullptr);
  app.handle({hog::Key::kStart, hog::Press::kShort}, 4000);  // done: ready for a new ride
  CHECK(app.mode() == hog::AppMode::kRide);
  CHECK(engine.snapshot().state == hog::RideTimer::State::kIdle);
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
  lv_obj_t* chip = lv_obj_get_child(root, -2);  // the lap banner is the last child
  lv_obj_t* dots = lv_obj_get_child(root, -3);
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

namespace {

std::optional<std::int64_t> test_clock() { return 1700000000; }

// Starts a ride and runs it for `seconds` at 200 W, one App::tick per second.
hog::Millis ride_for(hog::App& app, hog::RideEngine& engine, int seconds, hog::Millis t = 0) {
  if (engine.snapshot().state == hog::RideTimer::State::kIdle) {
    app.handle({hog::Key::kStart, hog::Press::kShort}, t);
  }
  for (int i = 0; i < seconds; ++i, t += 1000) {
    engine.on_power({t, 200, std::nullopt});
    engine.tick(t);
    app.tick(t);
  }
  return t;
}

}  // namespace

TEST_CASE("end prompt: Resume goes back to the ride") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark};
  const hog::Millis t = ride_for(app, engine, 5);
  app.handle({hog::Key::kStart, hog::Press::kLong}, t);
  REQUIRE(app.mode() == hog::AppMode::kEndPrompt);
  app.handle({hog::Key::kStart, hog::Press::kLong}, t);  // a second stop press changes nothing
  CHECK(app.mode() == hog::AppMode::kEndPrompt);
  app.handle({hog::Key::kPower, hog::Press::kShort}, t);  // Discard
  app.handle({hog::Key::kPower, hog::Press::kShort}, t);  // Resume
  app.handle({hog::Key::kPower, hog::Press::kShort}, t);  // stays on the last option
  app.handle({hog::Key::kLap, hog::Press::kShort}, t);    // back up to Discard
  app.handle({hog::Key::kPower, hog::Press::kShort}, t);  // Resume
  app.handle({hog::Key::kStart, hog::Press::kShort}, t);
  CHECK(app.mode() == hog::AppMode::kRide);
  CHECK(engine.snapshot().state == hog::RideTimer::State::kRunning);
}

TEST_CASE("end prompt: Discard asks again, Keep returns, Discard deletes the ride") {
  make_display();
  hog::MemStorage st;
  hog::Recorder rec{st, test_clock};
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kLight, 0, hog::default_pages(), &rec};
  const hog::Millis t = ride_for(app, engine, 15);
  CHECK(st.exists(hog::Recorder::kCurrentFit));
  app.handle({hog::Key::kStart, hog::Press::kLong}, t);
  app.handle({hog::Key::kPower, hog::Press::kShort}, t);
  app.handle({hog::Key::kStart, hog::Press::kShort}, t);
  REQUIRE(app.mode() == hog::AppMode::kDiscardConfirm);
  lv_refr_now(nullptr);
  app.handle({hog::Key::kPower, hog::Press::kShort}, t);  // Keep
  app.handle({hog::Key::kStart, hog::Press::kShort}, t);
  CHECK(app.mode() == hog::AppMode::kEndPrompt);
  app.handle({hog::Key::kPower, hog::Press::kShort}, t);  // Discard
  app.handle({hog::Key::kStart, hog::Press::kShort}, t);
  app.handle({hog::Key::kStart, hog::Press::kShort}, t);  // confirm Discard
  CHECK(app.mode() == hog::AppMode::kRide);
  CHECK(engine.snapshot().state == hog::RideTimer::State::kIdle);
  CHECK(st.list("rides").empty());
}

TEST_CASE("end prompt: Save writes the file and shows the summary") {
  make_display();
  hog::MemStorage st;
  hog::Recorder rec{st, test_clock};
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark, 0, hog::default_pages(), &rec};
  hog::Millis t = ride_for(app, engine, 30);
  app.handle({hog::Key::kLap, hog::Press::kShort}, t - 1000);
  t = ride_for(app, engine, 20, t);
  app.handle({hog::Key::kStart, hog::Press::kLong}, t);
  app.handle({hog::Key::kStart, hog::Press::kShort}, t);
  REQUIRE(app.mode() == hog::AppMode::kSummary);
  CHECK(st.list("rides") == std::vector<std::string>{"2023-11-14-221320.fit"});
  CHECK(app.summary_title() == "Ride saved");
  lv_refr_now(nullptr);
  app.handle({hog::Key::kPower, hog::Press::kShort}, t);  // scrolls to the laps
  app.handle({hog::Key::kLap, hog::Press::kShort}, t);
  lv_refr_now(nullptr);
  app.handle({hog::Key::kStart, hog::Press::kShort}, t);
  CHECK(app.mode() == hog::AppMode::kRide);
}

TEST_CASE("stop while idle does nothing") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark};
  app.handle({hog::Key::kStart, hog::Press::kLong}, 0);
  CHECK(app.mode() == hog::AppMode::kRide);
  CHECK(engine.snapshot().state == hog::RideTimer::State::kIdle);
}

TEST_CASE("lap banner shows the lap number and last lap time for 3 s") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark};
  hog::Millis t = ride_for(app, engine, 61);
  CHECK_FALSE(app.ride_screen().banner_visible());
  app.handle({hog::Key::kLap, hog::Press::kShort}, t - 1000);
  CHECK(app.ride_screen().banner_visible());
  CHECK(app.ride_screen().banner_text() == "LAP 2 1:00");
  lv_refr_now(nullptr);
  t = ride_for(app, engine, 2, t);
  CHECK(app.ride_screen().banner_visible());
  t = ride_for(app, engine, 2, t);
  CHECK_FALSE(app.ride_screen().banner_visible());
}
