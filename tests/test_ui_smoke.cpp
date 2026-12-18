#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <algorithm>
#include <doctest/doctest.h>
#include <lvgl.h>

#include <array>
#include <cstdint>

#include "core/io/gpx.hpp"
#include "core/nav/course.hpp"
#include "core/nav/route_library.hpp"
#include "core/record/recorder.hpp"
#include "core/replay/replay.hpp"
#include "hal/buzzer.hpp"
#include "hal/fake_wireless.hpp"
#include "nav_fixtures.hpp"
#include "core/ride/ride_engine.hpp"
#include "core/util/geo.hpp"
#include "core/transfer/phone_link.hpp"
#include "hal/fake_ble_central.hpp"
#include "hal/mem_storage.hpp"
#include "ui/app.hpp"
#include "ui/field_view.hpp"
#include "ui/layout.hpp"
#include "ui/map_layer.hpp"
#include "ui/splash_screen.hpp"
#include "ui/status_bar.hpp"

#include <string>
#include <memory>
#include <thread>
#include <vector>

namespace {

void flush_noop(lv_display_t* disp, const lv_area_t*, std::uint8_t*) { lv_display_flush_ready(disp); }

// LVGL and one display, set up by whichever test runs first. Every test that touches LVGL
// calls this, so any one of them can run alone (-tc=...) or in any order.
lv_display_t* make_display() {
  static std::array<std::uint8_t, 240 * 40 * 2> buf;
  static lv_display_t* disp = nullptr;
  if (disp != nullptr) return disp;
  lv_init();
  disp = lv_display_create(240, 320);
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

  app.handle({hog::Key::kPower, hog::Press::kShort}, 0);  // Power is only power: sleep
  CHECK(app.ride_screen().page_index() == 0);
  CHECK(app.asleep());
  app.handle({hog::Key::kPower, hog::Press::kShort}, 0);  // and wake
  CHECK_FALSE(app.asleep());
  app.ride_screen().next_page();  // what a swipe does
  CHECK(app.ride_screen().page_index() == 1);
  app.handle({hog::Key::kLap, hog::Press::kShort}, 0);  // Idle: previous page
  CHECK(app.ride_screen().page_index() == 0);
  app.handle({hog::Key::kLap, hog::Press::kShort}, 0);  // wraps to the last page
  CHECK(app.ride_screen().page_index() == 4);
  app.handle({hog::Key::kLap, hog::Press::kLong}, 0);  // no home screen here: nothing
  CHECK(app.mode() == hog::AppMode::kRide);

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
  make_display();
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
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  auto page = hog::make_page("BIG", "full", {hog::FieldId::kSpeed});
  REQUIRE(page.has_value());
  hog::App app{engine, hog::ThemeMode::kDark, 0, {*page}};
  app.refresh();
  lv_refr_now(nullptr);
  CHECK(app.ride_screen().page_index() == 0);
  app.ride_screen().next_page();  // one page: stays put
  CHECK(app.ride_screen().page_index() == 0);
  lv_refr_now(nullptr);
}

TEST_CASE("in a tall cell the value is centred below the label, not pinned to the bottom") {
  make_display();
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
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kLight};  // Idle: PRESS START
  lv_obj_t* root = app.ride_screen().root();
  lv_obj_update_layout(root);
  lv_obj_t* chip = lv_obj_get_child(root, -3);  // then the lap banner and the pause alert
  lv_obj_t* dots = lv_obj_get_child(root, -4);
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
  app.handle({hog::Key::kLap, hog::Press::kShort}, t);  // Discard
  app.handle({hog::Key::kLap, hog::Press::kShort}, t);  // Resume
  app.handle({hog::Key::kLap, hog::Press::kShort}, t);  // round to Save ride
  app.handle({hog::Key::kLap, hog::Press::kShort}, t);  // Discard
  app.handle({hog::Key::kLap, hog::Press::kShort}, t);  // Resume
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
  app.handle({hog::Key::kLap, hog::Press::kShort}, t);  // Discard
  app.handle({hog::Key::kStart, hog::Press::kShort}, t);
  REQUIRE(app.mode() == hog::AppMode::kDiscardConfirm);
  lv_refr_now(nullptr);
  app.handle({hog::Key::kLap, hog::Press::kShort}, t);  // Keep
  app.handle({hog::Key::kStart, hog::Press::kShort}, t);
  CHECK(app.mode() == hog::AppMode::kEndPrompt);
  app.handle({hog::Key::kLap, hog::Press::kShort}, t);  // Discard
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
  app.handle({hog::Key::kLap, hog::Press::kShort}, t);  // scrolls to the laps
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

namespace {

struct FakeBuzzer : hog::Buzzer {
  std::vector<hog::Sound> sounds;
  void play(hog::Sound s) override { sounds.push_back(s); }
};

hog::Course nav_route() {
  auto c = hog::parse_course(navfix::read("nav_route.gpx"), "Test route");
  REQUIRE(c.has_value());
  return std::move(*c);
}

// Rides nav_ride.gpx through the engine and app from `from_s` to `to_s`.
void nav_ride(hog::App& app, hog::RideEngine& engine, hog::Replay& r, int from_s, int to_s) {
  if (engine.snapshot().state == hog::RideTimer::State::kIdle) {
    app.handle({hog::Key::kStart, hog::Press::kShort}, 0);
  }
  for (int s = from_s; s <= to_s; ++s) {
    const hog::Millis t = s * 1000LL;
    r.advance_to(t, engine);
    engine.tick(t);
    app.tick(t);
  }
}

hog::Replay nav_replay() { return hog::Replay{hog::parse_gpx_track(navfix::read_text("nav_ride.gpx"))}; }

}  // namespace

TEST_CASE("ui: turn banner floats over a data page") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  engine.set_route(nav_route());
  hog::App app{engine, hog::ThemeMode::kDark};
  hog::Replay r = nav_replay();
  REQUIRE(app.ride_screen().page_kind() == hog::PageKind::kMap);  // the MAP page comes up
  app.ride_screen().next_page();
  REQUIRE(app.ride_screen().page_kind() == hog::PageKind::kData);  // POWER
  nav_ride(app, engine, r, 0, 500);  // about 4000 m, 400 m before the first right
  CHECK_FALSE(app.ride_screen().nav_visible());
  nav_ride(app, engine, r, 501, 525);  // about 200 m before it
  CHECK(app.ride_screen().page_index() == 2);
  CHECK(app.ride_screen().nav_visible());
  CHECK(app.ride_screen().nav_text().rfind("RIGHT ", 0) == 0);
  CHECK(app.ride_screen().nav_text().find(" m") != std::string::npos);
  lv_refr_now(nullptr);
  // On the map page the turn is in the map's own strip, not floating over it.
  app.ride_screen().prev_page();
  CHECK(app.ride_screen().page_kind() == hog::PageKind::kMap);
  CHECK_FALSE(app.ride_screen().nav_visible());
  app.ride_screen().next_page();
  CHECK(app.ride_screen().nav_visible());
  nav_ride(app, engine, r, 526, 560);  // well past the turn
  CHECK_FALSE(app.ride_screen().nav_visible());
}

TEST_CASE("ui: buzzer plays turn ahead, then turn now") {
  make_display();
  FakeBuzzer buzzer;
  hog::RideEngine engine{hog::UserProfile{}};
  engine.set_route(nav_route());
  hog::App app{engine, hog::ThemeMode::kDark, 0, hog::default_pages(), nullptr, &buzzer};
  hog::Replay r = nav_replay();
  nav_ride(app, engine, r, 0, 560);
  CHECK(buzzer.sounds == std::vector<hog::Sound>{hog::Sound::kTurnAhead, hog::Sound::kTurnNow});
}

TEST_CASE("ui: off course banner replaces the turn and clears") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  engine.set_route(nav_route());
  hog::App app{engine, hog::ThemeMode::kLight};
  hog::Replay r = nav_replay();
  bool saw_off = false;
  bool saw_back = false;
  for (int s = 0; s <= 1100; ++s) {
    nav_ride(app, engine, r, s, s);
    const std::string text = app.ride_screen().nav_text();
    if (app.ride_screen().nav_visible() && text.rfind("OFF COURSE ", 0) == 0) {
      saw_off = true;
      lv_refr_now(nullptr);
    }
    if (saw_off && app.ride_screen().nav_visible() && text == "BACK ON COURSE") saw_back = true;
  }
  CHECK(saw_off);
  CHECK(saw_back);
  CHECK_FALSE(engine.snapshot().off_course);
}

TEST_CASE("ui: no route, no banner") {
  make_display();
  FakeBuzzer buzzer;
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark, 0, hog::default_pages(), nullptr, &buzzer};
  ride_for(app, engine, 30);
  CHECK_FALSE(app.ride_screen().nav_visible());
  CHECK(buzzer.sounds.empty());
}

TEST_CASE("ui: map page renders with a route and says No route loaded without one") {
  make_display();
  using F = hog::FieldId;
  const std::vector<hog::PageLayout> pages = {
      *hog::make_page("MAP", "map_2", {F::kSpeed, F::kTurnDistance}),
      *hog::make_page("UP", "elevation_2", {F::kDistRemaining, F::kAscentRemaining}),
      *hog::make_page("HILL", "climb_2", {F::kClimbRemaining, F::kGrade}),
      *hog::make_page("RIDE", "full", {F::kSpeed})};
  {
    hog::RideEngine engine{hog::UserProfile{}};
    hog::App app{engine, hog::ThemeMode::kDark, 0, pages};
    CHECK(app.ride_screen().page_count() == 4);
    for (int i = 0; i < 3; ++i) {
      CHECK(app.ride_screen().route_view_message().rfind("No route", 0) == 0);
      lv_refr_now(nullptr);
      app.ride_screen().next_page();
    }
    CHECK(app.ride_screen().page_kind() == hog::PageKind::kData);
    CHECK(app.ride_screen().route_view_message().empty());
  }
  hog::RideEngine engine{hog::UserProfile{}};
  engine.set_route(nav_route());
  hog::App app{engine, hog::ThemeMode::kLight, 0, pages};
  hog::Replay r = nav_replay();
  nav_ride(app, engine, r, 0, 300);
  CHECK(app.ride_screen().page_count() == 4);  // the rider already has a map page
  CHECK(app.ride_screen().page_kind() == hog::PageKind::kMap);
  CHECK(app.ride_screen().route_view_message().empty());
  CHECK(app.ride_screen().map_point_count() > 10);
  lv_refr_now(nullptr);
  app.ride_screen().next_page();
  CHECK(app.ride_screen().route_view_message().empty());
  lv_refr_now(nullptr);
  app.ride_screen().next_page();
  CHECK(app.ride_screen().route_view_message().empty());  // on the first climb
  lv_refr_now(nullptr);
  nav_ride(app, engine, r, 301, 2700);  // past the last climb
  CHECK(app.ride_screen().route_view_message() == "No climbs ahead");
  lv_refr_now(nullptr);
}

TEST_CASE("ui: without a map page of their own, one is shown first when a route loads") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  std::vector<hog::PageLayout> pages = hog::default_pages();
  pages.erase(pages.begin() + 1);  // no MAP page
  hog::App app{engine, hog::ThemeMode::kDark, 0, pages};
  app.ride_screen().next_page();
  CHECK(app.ride_screen().page_count() == 4);
  CHECK(app.ride_screen().page_kind() == hog::PageKind::kData);
  engine.set_route(nav_route());
  app.tick(0);
  CHECK(app.ride_screen().page_count() == 5);
  CHECK(app.ride_screen().page_index() == 0);
  CHECK(app.ride_screen().page_kind() == hog::PageKind::kMap);
  lv_refr_now(nullptr);
  engine.set_route(std::nullopt);
  app.tick(1000);
  CHECK(app.ride_screen().page_count() == 4);
  CHECK(app.ride_screen().page_kind() == hog::PageKind::kData);
}

namespace {

void put_route(hog::MemStorage& st, const std::string& path, const std::string& fixture) {
  const auto bytes = navfix::read(fixture);
  REQUIRE(st.append(path, bytes));
}

void press(hog::App& app, hog::Key k, hog::Press p = hog::Press::kShort, hog::Millis t = 0) {
  app.handle({k, p}, t);
}

}  // namespace

TEST_CASE("ui: the route list opens, a route's details show and Navigate starts the ride") {
  make_display();
  hog::MemStorage st;
  put_route(st, "routes/loop.gpx", "nav_route.gpx");
  REQUIRE(st.append("routes/broken.gpx", std::vector<std::uint8_t>{'x'}));
  hog::RouteLibrary lib{st};
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark, 0, hog::default_pages(), nullptr, nullptr, &lib};
  app.open_routes();
  REQUIRE(app.mode() == hog::AppMode::kRouteList);
  const hog::RouteListScreen* list = app.route_list();
  REQUIRE(list != nullptr);
  REQUIRE(list->row_count() == 2);
  CHECK(list->row(0).name == "ComputerHog test route");  // readable routes first
  CHECK(list->row(0).detail == "21.0 km, 115 m");        // 2 m hysteresis drops 1 m
  CHECK(list->row(0).outline.size() > 2);
  CHECK(list->row(0).tag.empty());                       // no position yet
  CHECK(list->row(1).name == "broken");
  CHECK(list->row(1).detail == "Can't read");
  CHECK(list->count_text() == "2 saved");
  CHECK(list->order_text() == "By name");
  lv_refr_now(nullptr);

  press(app, hog::Key::kStart);
  REQUIRE(app.mode() == hog::AppMode::kRouteDetail);
  const hog::RouteDetailScreen* detail = app.route_detail_screen();
  REQUIRE(detail != nullptr);
  CHECK(detail->detail().name == "ComputerHog test route");
  CHECK(detail->detail().stats[0].value == "21.0");
  CHECK(detail->detail().stats[0].unit == "km");
  CHECK(detail->detail().stats[1].value == "115");
  CHECK(detail->detail().primary == "Navigate");
  CHECK_FALSE(detail->detail().heights.empty());
  CHECK_FALSE(detail->shows_you());
  CHECK(detail->selected() == hog::RouteDetailScreen::kPrimary);
  lv_refr_now(nullptr);

  // A long Lap goes back to the list, on the same row.
  press(app, hog::Key::kLap, hog::Press::kLong);
  REQUIRE(app.mode() == hog::AppMode::kRouteList);
  CHECK(app.route_list()->selected() == 0);
  press(app, hog::Key::kStart);
  press(app, hog::Key::kStart);  // Navigate: no position, so no question
  CHECK(app.mode() == hog::AppMode::kRide);
  REQUIRE(engine.navigator() != nullptr);
  CHECK(engine.snapshot().state == hog::RideTimer::State::kRunning);  // the ride started
  CHECK(app.active_route_name() == "ComputerHog test route");
  CHECK(app.ride_screen().page_kind() == hog::PageKind::kMap);

  // The unreadable one opens but cannot be followed.
  app.open_routes();
  REQUIRE(app.route_list()->row(0).tag == "Following");
  CHECK(app.route_list()->row(0).tag_ok);
  press(app, hog::Key::kLap);
  press(app, hog::Key::kStart);
  REQUIRE(app.mode() == hog::AppMode::kRouteDetail);
  CHECK(app.route_detail_screen()->detail().stats[0].value == "--");
  press(app, hog::Key::kStart);
  CHECK(app.mode() == hog::AppMode::kRouteDetail);
  CHECK(app.active_route_name() == "ComputerHog test route");
}

TEST_CASE("ui: Stop navigating on the details page clears the route") {
  make_display();
  hog::MemStorage st;
  put_route(st, "routes/loop.gpx", "nav_route.gpx");
  hog::RouteLibrary lib{st};
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kLight, 0, hog::default_pages(), nullptr, nullptr, &lib};
  app.open_routes();
  press(app, hog::Key::kStart);
  press(app, hog::Key::kStart);
  REQUIRE(engine.navigator() != nullptr);

  app.open_routes();
  press(app, hog::Key::kStart);
  REQUIRE(app.mode() == hog::AppMode::kRouteDetail);
  CHECK(app.route_detail_screen()->detail().primary == "Stop navigating");
  lv_refr_now(nullptr);
  press(app, hog::Key::kStart);
  CHECK(app.mode() == hog::AppMode::kRouteList);
  CHECK(engine.navigator() == nullptr);
  CHECK(app.active_route_name().empty());
  CHECK(app.route_list()->row(0).tag.empty());

  // A long Lap press closes the list without changing anything.
  press(app, hog::Key::kLap, hog::Press::kLong);
  CHECK(app.mode() == hog::AppMode::kRide);
  CHECK(app.theme() == hog::ThemeMode::kLight);
}

TEST_CASE("ui: Delete asks first, Keep is highlighted, and Delete removes the file") {
  make_display();
  hog::MemStorage st;
  put_route(st, "routes/loop.gpx", "nav_route.gpx");
  put_route(st, "routes/flat.gpx", "nav_flat_noele.gpx");
  hog::RouteLibrary lib{st};
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark, 0, hog::default_pages(), nullptr, nullptr, &lib};
  app.open_routes();
  REQUIRE(app.route_list()->row_count() == 2);
  const std::string first = app.route_list()->row(0).name;
  press(app, hog::Key::kStart);
  press(app, hog::Key::kLap);  // Delete
  CHECK(app.route_detail_screen()->selected() == hog::RouteDetailScreen::kDelete);
  lv_refr_now(nullptr);
  press(app, hog::Key::kStart);
  REQUIRE(app.mode() == hog::AppMode::kRouteDelete);
  CHECK(app.choice_screen()->subtitle() == first);
  CHECK(app.choice_screen()->selected() == 0);  // Keep
  press(app, hog::Key::kStart);                 // Keep
  REQUIRE(app.mode() == hog::AppMode::kRouteDetail);
  CHECK(lib.count() == 2);

  press(app, hog::Key::kLap);
  press(app, hog::Key::kStart);
  press(app, hog::Key::kLap);   // Delete
  press(app, hog::Key::kStart);
  REQUIRE(app.mode() == hog::AppMode::kRouteList);
  CHECK(lib.count() == 1);
  REQUIRE(app.route_list()->row_count() == 1);
  CHECK(app.route_list()->row(0).name != first);
}

TEST_CASE("ui: deleting the route being followed stops navigation") {
  make_display();
  hog::MemStorage st;
  put_route(st, "routes/loop.gpx", "nav_route.gpx");
  hog::RouteLibrary lib{st};
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark, 0, hog::default_pages(), nullptr, nullptr, &lib};
  app.open_routes();
  press(app, hog::Key::kStart);
  press(app, hog::Key::kStart);
  REQUIRE(engine.navigator() != nullptr);
  app.open_routes();
  press(app, hog::Key::kStart);
  press(app, hog::Key::kLap);
  press(app, hog::Key::kStart);
  press(app, hog::Key::kLap);   // Delete
  press(app, hog::Key::kStart);
  CHECK(engine.navigator() == nullptr);
  CHECK(app.active_route_name().empty());
  CHECK(lib.count() == 0);
  CHECK(app.route_list()->row_count() == 0);
  lv_refr_now(nullptr);
}

namespace {

void fix_at(hog::RideEngine& engine, hog::App& app, hog::Millis t, hog::LatLon p, float course = 0) {
  hog::GnssFix f;
  f.t = t;
  f.valid = true;
  f.pos = p;
  f.speed_mps = 5;
  f.course_deg = course;
  f.hdop = 1;
  f.sats = 9;
  engine.on_gnss(f);
  engine.tick(t);
  app.tick(t);
}

}  // namespace

TEST_CASE("ui: far from a route, Navigate asks how to start, and Go to start leads there") {
  make_display();
  hog::MemStorage st;
  put_route(st, "routes/loop.gpx", "nav_route.gpx");  // starts at 45.5, -122.65
  hog::RouteLibrary lib{st};
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark, 0, hog::default_pages(), nullptr, nullptr, &lib};
  const hog::LatLon start{45.5, -122.65};
  hog::Millis t = 0;
  fix_at(engine, app, t, hog::offset_north_m(start, -1500));  // 1.5 km south of the start
  REQUIRE(engine.snapshot().rider_pos.has_value());

  app.open_routes();
  CHECK(app.route_list()->order_text() == "Nearest first");
  CHECK(app.route_list()->row(0).tag == "1.5 km away");
  press(app, hog::Key::kStart);
  CHECK(app.route_detail_screen()->shows_you());
  press(app, hog::Key::kStart);  // Navigate
  REQUIRE(app.mode() == hog::AppMode::kRouteStart);
  REQUIRE(app.choice_screen()->option_count() == 3);
  CHECK(app.choice_screen()->option_text(0) == "Go to start");
  CHECK(app.choice_screen()->option_text(1) == "Join nearest point");
  CHECK(app.choice_screen()->option_text(2) == "Just start");
  lv_refr_now(nullptr);
  press(app, hog::Key::kLap, hog::Press::kLong);  // back to the details
  REQUIRE(app.mode() == hog::AppMode::kRouteDetail);
  press(app, hog::Key::kStart);
  press(app, hog::Key::kStart, hog::Press::kShort, t);  // Go to start
  REQUIRE(app.mode() == hog::AppMode::kRide);
  CHECK(engine.snapshot().state == hog::RideTimer::State::kRunning);
  REQUIRE(app.lead_target().has_value());
  CHECK(app.ride_screen().nav_text().find("TO START") != std::string::npos);

  // Ride north to the start: the lead-in ends there and the route takes over.
  for (int i = 1; i <= 160 && app.lead_target(); ++i) {
    t += 1000;
    fix_at(engine, app, t, hog::offset_north_m(start, -1500 + 10.0 * i));
  }
  CHECK_FALSE(app.lead_target().has_value());
  REQUIRE(engine.navigator() != nullptr);
  CHECK(app.ride_screen().nav_text().find("TO START") == std::string::npos);
}

TEST_CASE("ui: Join nearest point leads to the route, then follows it from there") {
  make_display();
  hog::MemStorage st;
  put_route(st, "routes/loop.gpx", "nav_route.gpx");  // north from 45.5, -122.65 for over 1 km
  hog::RouteLibrary lib{st};
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark, 0, hog::default_pages(), nullptr, nullptr, &lib};
  const hog::LatLon on_route = hog::offset_north_m({45.5, -122.65}, 800);
  const double deg_per_m = 1 / (111320 * std::cos(on_route.lat_deg * M_PI / 180));
  hog::Millis t = 0;
  auto west = [&](double m) { return hog::LatLon{on_route.lat_deg, on_route.lon_deg - m * deg_per_m}; };
  fix_at(engine, app, t, west(500), 90);
  app.open_routes();
  press(app, hog::Key::kStart);
  press(app, hog::Key::kStart);  // Navigate
  REQUIRE(app.mode() == hog::AppMode::kRouteStart);
  press(app, hog::Key::kLap);
  press(app, hog::Key::kStart, hog::Press::kShort, t);  // Join nearest point
  REQUIRE(app.lead_target().has_value());
  CHECK(app.ride_screen().nav_text().find("TO ROUTE") != std::string::npos);

  // Ride east to the route: the lead-in ends there and the route is loaded afresh.
  for (int i = 1; i <= 60 && app.lead_target(); ++i) {
    t += 1000;
    fix_at(engine, app, t, west(500 - 10.0 * i), 90);
  }
  CHECK_FALSE(app.lead_target().has_value());
  REQUIRE(engine.navigator() != nullptr);
  // Then north along it: not the wrong way, and well along the route.
  for (int i = 1; i <= 20; ++i) {
    t += 1000;
    fix_at(engine, app, t, hog::offset_north_m(on_route, 5.0 * i), 0);
  }
  CHECK_FALSE(engine.snapshot().wrong_way);
  CHECK_FALSE(engine.snapshot().off_course);
  CHECK(engine.snapshot().route_along_m > 700);
}

TEST_CASE("ui: close to a route, Navigate starts at once") {
  make_display();
  hog::MemStorage st;
  put_route(st, "routes/loop.gpx", "nav_route.gpx");
  hog::RouteLibrary lib{st};
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark, 0, hog::default_pages(), nullptr, nullptr, &lib};
  fix_at(engine, app, 0, hog::offset_north_m({45.5, -122.65}, -50));
  app.open_routes();
  press(app, hog::Key::kStart);
  press(app, hog::Key::kStart);
  CHECK(app.mode() == hog::AppMode::kRide);
  CHECK(engine.navigator() != nullptr);
  CHECK_FALSE(app.lead_target().has_value());
}

TEST_CASE("ui: Routes on the home screen opens the list, and Navigate starts the ride") {
  make_display();
  hog::MemStorage st;
  put_route(st, "routes/loop.gpx", "nav_route.gpx");
  hog::RouteLibrary lib{st};
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark, 0, hog::default_pages(), nullptr, nullptr, &lib};
  app.show_home();
  REQUIRE(app.home_screen() != nullptr);
  CHECK(app.home_screen()->routes_value() == "1 saved");
  press(app, hog::Key::kLap);  // Routes
  CHECK(app.home_screen()->selected() == hog::HomeScreen::kRoutes);
  lv_refr_now(nullptr);
  press(app, hog::Key::kStart);
  REQUIRE(app.mode() == hog::AppMode::kRouteList);
  press(app, hog::Key::kLap, hog::Press::kLong);  // back home
  CHECK(app.mode() == hog::AppMode::kHome);
  press(app, hog::Key::kStart);
  press(app, hog::Key::kStart);  // the route
  press(app, hog::Key::kStart);  // Navigate
  CHECK(app.mode() == hog::AppMode::kRide);
  CHECK(engine.snapshot().state == hog::RideTimer::State::kRunning);
  CHECK(engine.navigator() != nullptr);
}

TEST_CASE("ui: the route list during a ride keeps recording") {
  make_display();
  hog::MemStorage st;
  put_route(st, "routes/loop.gpx", "nav_route.gpx");
  hog::RouteLibrary lib{st};
  hog::Recorder rec{st, test_clock};
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark, 0, hog::default_pages(), &rec, nullptr, &lib};
  hog::Millis t = ride_for(app, engine, 15);
  const std::size_t before = st.read(hog::Recorder::kCurrentFit).value_or(std::vector<std::uint8_t>{}).size();
  app.open_routes();
  REQUIRE(app.mode() == hog::AppMode::kRouteList);
  t = ride_for(app, engine, 25, t);
  CHECK(engine.snapshot().state == hog::RideTimer::State::kRunning);
  CHECK(st.read(hog::Recorder::kCurrentFit).value_or(std::vector<std::uint8_t>{}).size() > before);
  CHECK(app.mode() == hog::AppMode::kRouteList);
  press(app, hog::Key::kStart, hog::Press::kShort, t);  // the route, mid-ride
  press(app, hog::Key::kStart, hog::Press::kShort, t);  // Navigate
  CHECK(app.mode() == hog::AppMode::kRide);
  CHECK(engine.navigator() != nullptr);
  CHECK(engine.snapshot().state == hog::RideTimer::State::kRunning);
}

TEST_CASE("ui: route received prompt Navigate and Later") {
  make_display();
  hog::MemStorage st;
  put_route(st, "routes/sent.tcx", "nav_route_cues.tcx");
  hog::RouteLibrary lib{st};
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark, 0, hog::default_pages(), nullptr, nullptr, &lib};
  app.route_received("routes/sent.tcx");
  REQUIRE(app.mode() == hog::AppMode::kRouteReceived);
  REQUIRE(app.choice_screen()->option_count() == 2);
  CHECK(app.choice_screen()->option_text(0) == "Navigate");
  CHECK(app.choice_screen()->option_text(1) == "Later");
  CHECK(app.choice_screen()->subtitle().find("21.0 km") != std::string::npos);
  CHECK(app.choice_screen()->selected() == 1);  // "Later" until the rider picks "Navigate"
  lv_refr_now(nullptr);
  press(app, hog::Key::kStart);  // Later
  CHECK(app.mode() == hog::AppMode::kRide);
  CHECK(engine.navigator() == nullptr);

  app.route_received("routes/sent.tcx");
  press(app, hog::Key::kLap);    // round to "Navigate"
  press(app, hog::Key::kStart);  // Navigate
  CHECK(app.mode() == hog::AppMode::kRide);
  REQUIRE(engine.navigator() != nullptr);
  CHECK(engine.navigator()->course().cues_from_file);
}

TEST_CASE("ui: a route with no elevation says so on the elevation and climb pages") {
  make_display();
  using F = hog::FieldId;
  hog::RideEngine engine{hog::UserProfile{}};
  auto c = hog::parse_course(navfix::read("nav_flat_noele.gpx"), "Flat");
  REQUIRE(c.has_value());
  engine.set_route(std::move(*c));
  const std::vector<hog::PageLayout> pages{
      *hog::make_page("UP", "elevation_2", {F::kAscentRemaining, F::kClimbAscentLeft}),
      *hog::make_page("HILL", "climb_2", {F::kClimbRemaining, F::kClimbAscentLeft})};
  hog::App app{engine, hog::ThemeMode::kLight, 0, pages};
  app.refresh();
  app.ride_screen().next_page();  // past the default MAP page added first
  REQUIRE(app.ride_screen().page_kind() == hog::PageKind::kElevation);
  CHECK(app.ride_screen().route_view_message() == "No elevation in this route");
  lv_refr_now(nullptr);
  app.ride_screen().next_page();
  REQUIRE(app.ride_screen().page_kind() == hog::PageKind::kClimb);
  CHECK(app.ride_screen().route_view_message() == "No elevation in this route");
  const hog::RideSnapshot& s = engine.snapshot();
  CHECK(hog::format_field(F::kAscentRemaining, s, hog::Units::kMetric).value == "--");
  CHECK(hog::format_field(F::kClimbAscentLeft, s, hog::Units::kMetric).value == "--");
  CHECK(hog::format_field(F::kClimbRemaining, s, hog::Units::kMetric).value == "--");
}

TEST_CASE("ui: a route received during a ride goes away by itself as Later") {
  make_display();
  hog::MemStorage st;
  put_route(st, "routes/sent.tcx", "nav_route_cues.tcx");
  hog::RouteLibrary lib{st};
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark, 0, hog::default_pages(), nullptr, nullptr, &lib};
  app.handle({hog::Key::kStart, hog::Press::kShort}, 0);  // riding
  app.tick(1000);
  app.route_received("routes/sent.tcx");
  REQUIRE(app.mode() == hog::AppMode::kRouteReceived);
  for (hog::Millis t = 2000; t <= 10000; t += 1000) {
    engine.tick(t);
    app.tick(t);
  }
  CHECK(app.mode() == hog::AppMode::kRouteReceived);  // up for 9 s so far
  for (hog::Millis t = 11000; t <= 13000; t += 1000) {
    engine.tick(t);
    app.tick(t);
  }
  CHECK(app.mode() == hog::AppMode::kRide);
  CHECK(engine.navigator() == nullptr);  // Later: kept in the list, not followed

  // Before a ride starts the question waits for an answer.
  hog::RideEngine idle{hog::UserProfile{}};
  hog::App home{idle, hog::ThemeMode::kDark, 0, hog::default_pages(), nullptr, nullptr, &lib};
  home.route_received("routes/sent.tcx");
  for (hog::Millis t = 0; t <= 30000; t += 1000) home.tick(t);
  CHECK(home.mode() == hog::AppMode::kRouteReceived);
}

TEST_CASE("ui: summary tells you how to upload and says when it has") {
  make_display();
  hog::MemStorage st;
  hog::Recorder rec{st, test_clock};
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark, 0, hog::default_pages(), &rec};
  hog::Millis t = ride_for(app, engine, 30);
  app.handle({hog::Key::kStart, hog::Press::kLong}, t);
  app.handle({hog::Key::kStart, hog::Press::kShort}, t);
  REQUIRE(app.mode() == hog::AppMode::kSummary);
  CHECK(app.summary_note() == "Open the ComputerHog page on your phone to upload to Strava");
  // An older ride reaching Strava says nothing about this one.
  app.rides_synced({"2020-01-01-000000.fit"}, t);
  CHECK(app.ride_screen().banner_text() == "SYNCED 1 ride");
  CHECK(app.summary_note() == "Open the ComputerHog page on your phone to upload to Strava");
  std::string saved;
  for (const std::string& f : st.list("rides")) {
    if (f.size() > 4 && f.substr(f.size() - 4) == ".fit") saved = f;
  }
  REQUIRE_FALSE(saved.empty());
  app.rides_synced({"2020-01-01-000000.fit", saved}, t);
  CHECK(app.summary_note() == "Uploaded to Strava");
  lv_refr_now(nullptr);
}

TEST_CASE("ui: summary of a ride that was not saved does not offer the upload") {
  make_display();
  // Storage where saving the finished ride fails (the journal itself still works).
  class NoSave : public hog::MemStorage {
   public:
    bool write_atomic(std::string_view path, std::span<const std::uint8_t> data) override {
      if (path.find("current") == std::string_view::npos) return false;
      return MemStorage::write_atomic(path, data);
    }
  } st;
  hog::Recorder rec{st, test_clock};
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark, 0, hog::default_pages(), &rec};
  hog::Millis t = ride_for(app, engine, 30);
  app.handle({hog::Key::kStart, hog::Press::kLong}, t);
  app.handle({hog::Key::kStart, hog::Press::kShort}, t);
  REQUIRE(app.mode() == hog::AppMode::kSummary);
  CHECK(app.summary_title() == "Ride not saved");
  CHECK(app.summary_note() == "Saving failed. The device tries again before your next ride");

  // Without a recorder the ride is only shown, and the note is empty.
  hog::RideEngine e2{hog::UserProfile{}};
  hog::App plain{e2, hog::ThemeMode::kDark, 0, hog::default_pages()};
  t = ride_for(plain, e2, 30);
  plain.handle({hog::Key::kStart, hog::Press::kLong}, t);
  plain.handle({hog::Key::kStart, hog::Press::kShort}, t);
  REQUIRE(plain.mode() == hog::AppMode::kSummary);
  CHECK(plain.summary_note().empty());
  lv_refr_now(nullptr);
}

TEST_CASE("ui: synced banner shows the count and goes away") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark};
  app.rides_synced({"a.fit"}, 1000);
  CHECK(app.ride_screen().banner_visible());
  CHECK(app.ride_screen().banner_text() == "SYNCED 1 ride");
  app.tick(3999);
  CHECK(app.ride_screen().banner_visible());
  app.tick(4001);
  CHECK_FALSE(app.ride_screen().banner_visible());
  app.rides_synced({"a.fit", "b.fit", "c.fit"}, 5000);
  CHECK(app.ride_screen().banner_text() == "SYNCED 3 rides");
  app.rides_synced({}, 5000);  // nothing new: no banner change
  CHECK(app.ride_screen().banner_text() == "SYNCED 3 rides");
}

TEST_CASE("ui: settings from the phone say they apply after a restart") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark};
  app.config_received("settings.json", 0);
  CHECK(app.ride_screen().banner_text() == "SETTINGS SAVED Restart to use");
}

TEST_CASE("ui: pages from the phone are used at once, and an edit on the unit starts from them") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark};
  std::vector<std::vector<hog::PageConfig>> saved;
  app.set_on_pages_changed([&](const std::vector<hog::PageConfig>& c) { saved.push_back(c); });
  // The phone sends one page; the editor is open with an unsaved change, which the file replaces.
  app.open_page_editor(0);
  app.page_editor()->toggle_visible();
  auto load = hog::parse_pages_json(R"({"version": 1, "pages": [
    {"name": "PHONE", "layout": "grid_4", "fields": ["heart_rate", "power_3s", "speed", "cadence"]}]})");
  REQUIRE(load.errors.empty());
  app.pages_received(load.configs, 0);
  CHECK(app.mode() == hog::AppMode::kRide);
  CHECK(app.page_editor() == nullptr);
  CHECK(app.ride_screen().banner_text() == "PAGES SAVED Now in use");
  REQUIRE(app.page_configs().size() == 1);
  CHECK(app.ride_screen().page_count() == 1);
  CHECK(saved.empty());  // nothing written over the phone's file
  lv_refr_now(nullptr);

  // Now an edit on the unit keeps the phone's page and changes one field.
  app.open_page_editor(0);
  app.page_editor()->open_field(3);
  app.page_editor()->pick_field(hog::FieldId::kDistance);
  app.page_editor()->done();
  REQUIRE(saved.size() == 1);
  REQUIRE(saved[0].size() == 1);
  CHECK(saved[0][0].name == "PHONE");
  CHECK(saved[0][0].fields ==
        std::vector<hog::FieldId>{hog::FieldId::kHeartRate, hog::FieldId::kPower3s, hog::FieldId::kSpeed,
                                  hog::FieldId::kDistance});
}

TEST_CASE("ui: a route received mid-ride does not take over Start and Lap") {
  make_display();
  hog::MemStorage st;
  put_route(st, "routes/loop.gpx", "nav_route.gpx");
  hog::RouteLibrary lib{st};
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark, 0, hog::default_pages(), nullptr, nullptr, &lib};
  app.open_routes();
  press(app, hog::Key::kStart);
  press(app, hog::Key::kStart);  // follow loop.gpx, the only route so far, and start riding
  put_route(st, "routes/sent.tcx", "nav_route_cues.tcx");
  REQUIRE(engine.navigator() != nullptr);
  REQUIRE_FALSE(engine.navigator()->course().cues_from_file);
  REQUIRE(engine.snapshot().state == hog::RideTimer::State::kRunning);
  engine.tick(1000);
  app.tick(1000);

  // Start pauses as usual and closes the question as "Later": the route followed is kept.
  app.route_received("routes/sent.tcx");
  REQUIRE(app.mode() == hog::AppMode::kRouteReceived);
  press(app, hog::Key::kStart, hog::Press::kShort, 2000);
  CHECK(app.mode() == hog::AppMode::kRide);
  CHECK(engine.snapshot().state == hog::RideTimer::State::kPaused);
  CHECK_FALSE(engine.navigator()->course().cues_from_file);  // still loop.gpx
  press(app, hog::Key::kStart, hog::Press::kShort, 3000);  // resume
  REQUIRE(engine.snapshot().state == hog::RideTimer::State::kRunning);

  // Lap closes a lap.
  app.route_received("routes/sent.tcx");
  const int lap = engine.snapshot().lap_number;
  press(app, hog::Key::kLap, hog::Press::kShort, 4000);
  CHECK(app.mode() == hog::AppMode::kRide);
  CHECK(engine.snapshot().lap_number == lap + 1);
  CHECK_FALSE(engine.navigator()->course().cues_from_file);

  // A long Start navigates.
  app.route_received("routes/sent.tcx");
  press(app, hog::Key::kStart, hog::Press::kLong, 6000);
  CHECK(app.mode() == hog::AppMode::kRide);
  CHECK(engine.snapshot().state == hog::RideTimer::State::kRunning);  // not an end-ride prompt
  REQUIRE(engine.navigator() != nullptr);
  CHECK(engine.navigator()->course().cues_from_file);  // the TCX, not the GPX followed before
}

TEST_CASE("ui: a route not from the list keeps going when the list opens") {
  make_display();
  hog::MemStorage st;
  put_route(st, "routes/loop.gpx", "nav_route.gpx");
  hog::RouteLibrary lib{st};
  hog::RideEngine engine{hog::UserProfile{}};
  auto c = hog::parse_course(navfix::read("nav_flat_noele.gpx"), "Flat");
  REQUIRE(c.has_value());
  engine.set_route(std::move(*c));
  hog::App app{engine, hog::ThemeMode::kDark, 0, hog::default_pages(), nullptr, nullptr, &lib};
  app.set_active_route_name("Flat");
  app.open_routes();
  REQUIRE(app.mode() == hog::AppMode::kRouteList);
  REQUIRE(app.route_list()->row_count() == 1);
  CHECK(app.route_list()->row(0).tag.empty());  // not the one followed
  press(app, hog::Key::kLap, hog::Press::kLong);
  CHECK(app.mode() == hog::AppMode::kRide);
  CHECK(engine.navigator() != nullptr);  // still navigating
}

namespace {
std::size_t count_objects(lv_obj_t* o) {
  std::size_t n = 1;
  for (std::uint32_t i = 0; i < lv_obj_get_child_count(o); ++i) n += count_objects(lv_obj_get_child(o, static_cast<std::int32_t>(i)));
  return n;
}
}  // namespace

TEST_CASE("ui: a summary with hundreds of laps lists a bounded number of them") {
  make_display();
  std::vector<hog::LapSummary> laps(300);
  for (std::size_t i = 0; i < laps.size(); ++i) {
    laps[i].index = static_cast<int>(i);
    laps[i].timer_ms = 60000;
    laps[i].distance_m = 500;
  }
  hog::RideSnapshot totals;
  hog::SummaryScreen few("Ride saved", "", totals, std::vector<hog::LapSummary>(laps.begin(), laps.begin() + 40),
                         hog::Units::kMetric, hog::ThemeMode::kDark);
  hog::SummaryScreen many("Ride saved", "", totals, laps, hog::Units::kMetric, hog::ThemeMode::kDark);
  CHECK(count_objects(many.root()) == count_objects(few.root()) + 1);  // and the "more laps" line
}

TEST_CASE("ui: the route list shows at most 40 routes, the one followed first") {
  make_display();
  hog::MemStorage st;
  for (int i = 0; i < 60; ++i) {
    char name[32];
    std::snprintf(name, sizeof name, "routes/r%02d.gpx", i);
    put_route(st, name, "nav_flat_noele.gpx");
  }
  put_route(st, "routes/a.gpx", "nav_loop.gpx");  // "Test loop": sorts after every "Flat ..."
  hog::RouteLibrary lib{st};
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark, 0, hog::default_pages(), nullptr, nullptr, &lib};
  app.open_routes();
  REQUIRE(app.mode() == hog::AppMode::kRouteList);
  CHECK(app.route_list()->row_count() == 40);
  CHECK(app.route_list()->count_text() == "40 of 61");
  for (int i = 0; i < 40; ++i) CHECK(app.route_list()->row(i).name != "Test loop");
  press(app, hog::Key::kLap, hog::Press::kLong);
  // Follow the last route by name (sent from the phone), then open the list again: it is
  // listed first.
  app.route_received("routes/a.gpx");
  press(app, hog::Key::kLap);
  press(app, hog::Key::kStart);
  REQUIRE(app.active_route_name() == "Test loop");
  app.open_routes();
  CHECK(app.route_list()->row_count() == 40);
  CHECK(app.route_list()->row(0).name == "Test loop");
  CHECK(app.route_list()->row(0).tag == "Following");
  CHECK(app.route_list()->selected() == 0);
}

namespace {

// A finger on the screen for the swipe test: pressed at (x, y) while `down`.
struct FakeFinger {
  int32_t x = 0, y = 0;
  bool down = false;
};

void read_finger(lv_indev_t* indev, lv_indev_data_t* data) {
  const auto* f = static_cast<const FakeFinger*>(lv_indev_get_user_data(indev));
  data->point.x = f->x;
  data->point.y = f->y;
  data->state = f->down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

// Drags from x0 to x1 at mid height in 20 px steps, 10 ms apart, then lifts the finger.
void swipe(lv_indev_t* indev, FakeFinger& f, int32_t x0, int32_t x1) {
  f.x = x0;
  f.y = 160;
  f.down = true;
  lv_indev_read(indev);
  const int32_t step = x1 > x0 ? 20 : -20;
  for (int32_t x = x0; x != x1; x += step) {
    f.x = x + step;
    lv_tick_inc(10);
    lv_indev_read(indev);
  }
  f.down = false;
  lv_tick_inc(10);
  lv_indev_read(indev);
}

}  // namespace

TEST_CASE("ui: swiping the screen changes page") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark};
  app.refresh();
  lv_refr_now(nullptr);

  FakeFinger finger;
  lv_indev_t* indev = lv_indev_create();
  lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(indev, read_finger);
  lv_indev_set_user_data(indev, &finger);
  lv_indev_set_mode(indev, LV_INDEV_MODE_EVENT);  // read only when the test says so

  REQUIRE(app.ride_screen().page_index() == 0);
  swipe(indev, finger, 200, 40);  // right to left: next page
  CHECK(app.ride_screen().page_index() == 1);
  swipe(indev, finger, 40, 200);  // left to right: previous page
  CHECK(app.ride_screen().page_index() == 0);
  swipe(indev, finger, 40, 200);  // wraps to the last page
  CHECK(app.ride_screen().page_index() == 4);

  lv_indev_delete(indev);
}

namespace {

// Presses and lifts a finger at (x, y), then lets LVGL run what the tap queued.
void tap(lv_indev_t* indev, FakeFinger& f, int32_t x, int32_t y) {
  f.x = x;
  f.y = y;
  f.down = true;
  lv_indev_read(indev);
  lv_tick_inc(30);
  f.down = false;
  lv_indev_read(indev);
  lv_tick_inc(10);
  lv_timer_handler();
}

lv_indev_t* make_finger(FakeFinger& finger) {
  lv_indev_t* indev = lv_indev_create();
  lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(indev, read_finger);
  lv_indev_set_user_data(indev, &finger);
  lv_indev_set_mode(indev, LV_INDEV_MODE_EVENT);
  return indev;
}

struct FakeBacklight : hog::Backlight {
  std::vector<int> set;
  void set_pct(int pct) override { set.push_back(pct); }
};

}  // namespace

TEST_CASE("ui: home has Ride highlighted, Lap moves and Start chooses") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark};
  app.show_home();
  REQUIRE(app.mode() == hog::AppMode::kHome);
  REQUIRE(app.home_screen() != nullptr);
  CHECK(app.home_screen()->selected() == hog::HomeScreen::kRide);
  CHECK(app.home_screen()->ride_detail() == "Waiting for GPS");
  lv_refr_now(nullptr);
  press(app, hog::Key::kStart);
  CHECK(app.mode() == hog::AppMode::kRide);
  CHECK(engine.snapshot().state == hog::RideTimer::State::kIdle);  // Start there starts the ride

  press(app, hog::Key::kLap, hog::Press::kLong);  // idle: back home
  CHECK(app.mode() == hog::AppMode::kHome);
  press(app, hog::Key::kLap);
  CHECK(app.home_screen()->selected() == hog::HomeScreen::kRoutes);
  press(app, hog::Key::kLap);
  CHECK(app.home_screen()->selected() == hog::HomeScreen::kSettings);
  press(app, hog::Key::kStart);
  CHECK(app.mode() == hog::AppMode::kSettings);
  press(app, hog::Key::kLap, hog::Press::kLong);
  CHECK(app.mode() == hog::AppMode::kHome);
}

TEST_CASE("ui: home shows the date and the route being followed") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  engine.set_clock(1'765'800'000, 0);  // Monday 15 Dec 2025, 12:00 UTC
  engine.tick(0);
  hog::App app{engine, hog::ThemeMode::kLight};
  app.set_active_route_name("Saturday hills");
  app.show_home();
  CHECK(app.home_screen()->date_text() == "Monday 15 Dec");
  CHECK(app.home_screen()->ride_detail() == "Waiting for GPS, Saturday hills");
  CHECK(hog::format_home_date(1'765'800'000, 12 * 60) == "Tuesday 16 Dec");
  lv_refr_now(nullptr);
}

TEST_CASE("ui: tapping home and settings rows chooses them") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark};
  app.show_home();
  lv_refr_now(nullptr);
  FakeFinger finger;
  lv_indev_t* indev = make_finger(finger);

  tap(indev, finger, 120, 244);  // Settings
  REQUIRE(app.mode() == hog::AppMode::kSettings);
  tap(indev, finger, 120, 66 + 44 + 20);  // the second row, Theme
  CHECK(app.theme() == hog::ThemeMode::kLight);
  CHECK(app.settings_screen()->value(1) == "Light");
  tap(indev, finger, 40, 42);  // the back arrow
  REQUIRE(app.mode() == hog::AppMode::kHome);
  tap(indev, finger, 120, 140);  // Ride
  CHECK(app.mode() == hog::AppMode::kRide);

  lv_indev_delete(indev);
}

TEST_CASE("ui: settings change brightness and theme and report them") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark};
  FakeBacklight light;
  app.set_backlight(&light, 80);
  std::vector<std::pair<hog::ThemeMode, int>> saved;
  app.set_on_settings_changed([&](const hog::DeviceSettings& d) {
    saved.emplace_back(d.dark_theme ? hog::ThemeMode::kDark : hog::ThemeMode::kLight, d.brightness_pct);
  });
  app.show_home();
  app.open_settings();
  REQUIRE(app.mode() == hog::AppMode::kSettings);
  const hog::SettingsScreen* s = app.settings_screen();
  REQUIRE(s->row_count() == 11);
  CHECK(s->label(0) == "Brightness");
  CHECK(s->value(0) == "80%");
  CHECK(s->value(1) == "Dark");
  CHECK(s->label(2) == "Data screens");
  CHECK(s->value(2) == "5 shown");
  CHECK(s->label(3) == "Zones");
  CHECK(s->value(3) == "FTP 250 W");
  CHECK(s->label(4) == "Date and time");
  CHECK(s->value(4) == "UTC");
  CHECK(s->label(5) == "Sensors");  // Routes moved to the home screen
  CHECK(s->label(6) == "Wi-Fi");
  CHECK(s->value(6) == "Not available");
  CHECK(s->label(7) == "Phone");
  CHECK(s->value(7) == "Not available");
  CHECK(s->label(8) == "Updates");
  CHECK(s->label(9) == "USB drive");
  CHECK(s->value(9) == "Not here");  // no USB drive mode in tests
  CHECK(s->label(10) == "Turn off");
  lv_refr_now(nullptr);

  press(app, hog::Key::kStart);  // 80 -> 100
  press(app, hog::Key::kStart);  // round to 20
  CHECK(app.brightness_pct() == 20);
  CHECK(light.set == std::vector<int>{80, 100, 20});
  CHECK(s->value(0) == "20%");
  press(app, hog::Key::kLap);
  press(app, hog::Key::kStart);  // Theme
  CHECK(app.theme() == hog::ThemeMode::kLight);
  CHECK(app.ride_screen().root() != nullptr);
  REQUIRE(saved.size() == 3);
  CHECK(saved.back() == std::pair{hog::ThemeMode::kLight, 20});
  lv_refr_now(nullptr);
}

TEST_CASE("ui: holding Power asks before switching off") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark};
  app.show_home();
  press(app, hog::Key::kPower);  // a short press does nothing
  CHECK(app.mode() == hog::AppMode::kHome);
  press(app, hog::Key::kPower, hog::Press::kLong);
  REQUIRE(app.mode() == hog::AppMode::kPowerConfirm);
  CHECK(app.choice_screen()->option_text(0) == "Turn off");
  CHECK(app.choice_screen()->selected() == 1);  // Cancel
  lv_refr_now(nullptr);
  press(app, hog::Key::kStart);  // Cancel
  CHECK(app.mode() == hog::AppMode::kHome);
  CHECK_FALSE(app.power_off_requested());

  press(app, hog::Key::kPower, hog::Press::kLong);
  press(app, hog::Key::kLap, hog::Press::kLong);  // also cancels
  CHECK(app.mode() == hog::AppMode::kHome);
  CHECK_FALSE(app.power_off_requested());

  press(app, hog::Key::kPower, hog::Press::kLong);
  press(app, hog::Key::kPower, hog::Press::kLong);  // a second hold confirms
  CHECK(app.power_off_requested());
}

TEST_CASE("ui: switching off during a ride saves it first") {
  make_display();
  hog::MemStorage st;
  hog::Recorder rec{st, test_clock};
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark, 0, hog::default_pages(), &rec};
  const hog::Millis t = ride_for(app, engine, 20);
  press(app, hog::Key::kStart, hog::Press::kLong, t);  // the end prompt is up
  REQUIRE(app.mode() == hog::AppMode::kEndPrompt);
  press(app, hog::Key::kPower, hog::Press::kLong, t);
  REQUIRE(app.mode() == hog::AppMode::kPowerConfirm);
  CHECK(app.choice_screen()->option_text(0) == "Save and turn off");
  CHECK(app.choice_screen()->subtitle() == "The ride is saved first.");
  press(app, hog::Key::kLap, hog::Press::kShort, t);  // round to "Save and turn off"
  press(app, hog::Key::kStart, hog::Press::kShort, t);
  CHECK(app.power_off_requested());
  CHECK(app.mode() == hog::AppMode::kSummary);
  CHECK(app.summary_title() == "Ride saved");
  CHECK(st.list("rides").size() == 1);
}

TEST_CASE("ui: after the summary the app goes home") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark};
  app.show_home();
  press(app, hog::Key::kStart);  // Ride
  const hog::Millis t = ride_for(app, engine, 10);
  press(app, hog::Key::kStart, hog::Press::kLong, t);
  press(app, hog::Key::kStart, hog::Press::kShort, t);  // Save ride
  REQUIRE(app.mode() == hog::AppMode::kSummary);
  press(app, hog::Key::kStart, hog::Press::kShort, t);
  CHECK(app.mode() == hog::AppMode::kHome);
  CHECK(engine.snapshot().state == hog::RideTimer::State::kIdle);
}

TEST_CASE("ui: tapping a choice chooses it") {
  make_display();
  hog::MemStorage st;
  put_route(st, "routes/sent.tcx", "nav_route_cues.tcx");
  hog::RouteLibrary lib{st};
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark, 0, hog::default_pages(), nullptr, nullptr, &lib};
  app.route_received("routes/sent.tcx");
  REQUIRE(app.mode() == hog::AppMode::kRouteReceived);
  lv_refr_now(nullptr);
  FakeFinger finger;
  lv_indev_t* indev = make_finger(finger);
  tap(indev, finger, 120, 104 + 25);  // the first option, Navigate
  CHECK(app.mode() == hog::AppMode::kRide);
  CHECK(engine.navigator() != nullptr);
  lv_indev_delete(indev);
}

namespace {

// Drags straight down from (120, y0) to (120, y1) in 20 px steps, then lifts the finger.
void swipe_down(lv_indev_t* indev, FakeFinger& f, int32_t y0, int32_t y1) {
  f.x = 120;
  f.y = y0;
  f.down = true;
  lv_indev_read(indev);
  for (int32_t y = y0; y < y1; y += 20) {
    f.y = y + 20;
    lv_tick_inc(10);
    lv_indev_read(indev);
  }
  f.down = false;
  lv_tick_inc(10);
  lv_indev_read(indev);
  lv_timer_handler();
}

}  // namespace

TEST_CASE("ui: a swipe down from the top during a ride opens the ride menu") {
  make_display();
  hog::MemStorage st;
  put_route(st, "routes/loop.gpx", "nav_route.gpx");
  hog::RouteLibrary lib{st};
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark, 0, hog::default_pages(), nullptr, nullptr, &lib};
  hog::Millis t = ride_for(app, engine, 10);
  lv_refr_now(nullptr);
  FakeFinger finger;
  lv_indev_t* indev = make_finger(finger);

  swipe_down(indev, finger, 150, 290);  // from the middle: nothing
  CHECK(app.mode() == hog::AppMode::kRide);
  swipe_down(indev, finger, 8, 200);  // from the status bar
  REQUIRE(app.mode() == hog::AppMode::kRideMenu);
  const hog::ChoiceScreen* menu = app.choice_screen();
  REQUIRE(menu->option_count() == 6);
  CHECK(menu->option_text(0) == "Edit this screen");
  CHECK(menu->option_text(1) == "Routes");
  CHECK(menu->option_detail(1) == "None");
  CHECK(menu->option_text(2) == "Sensors");
  CHECK(menu->option_detail(3) == "60%");
  CHECK(menu->option_text(5) == "Close");
  CHECK(engine.snapshot().state == hog::RideTimer::State::kRunning);  // the ride goes on
  lv_refr_now(nullptr);

  // Mid-ride the buttons stay on the ride: Lap closes the menu and laps.
  const int lap = engine.snapshot().lap_number;
  press(app, hog::Key::kLap, hog::Press::kShort, t);
  CHECK(app.mode() == hog::AppMode::kRide);
  CHECK(engine.snapshot().lap_number == lap + 1);
  // A long Start does not end the ride from under the menu.
  app.open_ride_menu();
  press(app, hog::Key::kStart, hog::Press::kLong, t);
  CHECK(app.mode() == hog::AppMode::kRideMenu);
  // Start closes it and pauses.
  press(app, hog::Key::kStart, hog::Press::kShort, t);
  CHECK(app.mode() == hog::AppMode::kRide);
  CHECK(engine.snapshot().state == hog::RideTimer::State::kPaused);
  press(app, hog::Key::kStart, hog::Press::kShort, t);  // resume
  t = ride_for(app, engine, 5, t);

  // Routes, by touch: pick one and the ride page comes back, following it.
  app.open_ride_menu();
  lv_refr_now(nullptr);
  tap(indev, finger, 120, 104 + 68 + 29);  // Routes
  REQUIRE(app.mode() == hog::AppMode::kRouteList);
  lv_refr_now(nullptr);
  tap(indev, finger, 120, 80 + 25);  // the route
  REQUIRE(app.mode() == hog::AppMode::kRouteDetail);
  lv_refr_now(nullptr);
  tap(indev, finger, 60, 250 + 19);  // Navigate
  CHECK(app.mode() == hog::AppMode::kRide);
  CHECK(engine.navigator() != nullptr);
  CHECK(engine.snapshot().state == hog::RideTimer::State::kRunning);
  app.open_ride_menu();
  CHECK(app.choice_screen()->option_detail(1) == "Following ComputerHog test route");
  press(app, hog::Key::kLap, hog::Press::kLong, t);  // closes
  CHECK(app.mode() == hog::AppMode::kRide);
  lv_indev_delete(indev);
}

TEST_CASE("ui: before a ride the ride menu works with the buttons too") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark};
  app.open_ride_menu();
  REQUIRE(app.mode() == hog::AppMode::kRideMenu);
  press(app, hog::Key::kLap);
  press(app, hog::Key::kLap);
  press(app, hog::Key::kLap);
  press(app, hog::Key::kStart);  // Brightness
  CHECK(app.brightness_pct() == 80);
  REQUIRE(app.mode() == hog::AppMode::kRideMenu);
  CHECK(app.choice_screen()->option_detail(3) == "80%");
  CHECK(app.choice_screen()->selected() == 3);
  press(app, hog::Key::kLap);
  press(app, hog::Key::kStart);  // Theme
  CHECK(app.theme() == hog::ThemeMode::kLight);
  CHECK(app.choice_screen()->option_detail(4) == "Light");
  press(app, hog::Key::kLap);
  press(app, hog::Key::kStart);  // Close
  CHECK(app.mode() == hog::AppMode::kRide);
}

TEST_CASE("ui: a swipe down on a map page after the menu was used does not reopen it") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  engine.set_route(nav_route());
  hog::App app{engine, hog::ThemeMode::kDark};
  const hog::Millis t = ride_for(app, engine, 5);
  REQUIRE(app.ride_screen().page_kind() == hog::PageKind::kMap);
  lv_refr_now(nullptr);
  FakeFinger finger;
  lv_indev_t* indev = make_finger(finger);
  swipe_down(indev, finger, 8, 200);
  REQUIRE(app.mode() == hog::AppMode::kRideMenu);
  press(app, hog::Key::kLap, hog::Press::kLong, t);
  REQUIRE(app.mode() == hog::AppMode::kRide);
  swipe_down(indev, finger, 150, 290);  // on the map itself
  CHECK(app.mode() == hog::AppMode::kRide);
  swipe_down(indev, finger, 100, 290);
  CHECK(app.mode() == hog::AppMode::kRide);
  lv_indev_delete(indev);
}

TEST_CASE("ui: the ride menu and Turn off? close by themselves after 10 s") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark};
  hog::Millis t = ride_for(app, engine, 5);
  app.open_ride_menu();  // timed from the last tick
  for (int i = 0; i < 8; ++i) {
    t += 1000;
    engine.tick(t);
    app.tick(t);
  }
  CHECK(app.mode() == hog::AppMode::kRideMenu);
  t = ride_for(app, engine, 2, t);
  CHECK(app.mode() == hog::AppMode::kRide);

  press(app, hog::Key::kPower, hog::Press::kLong, t);
  REQUIRE(app.mode() == hog::AppMode::kPowerConfirm);
  press(app, hog::Key::kLap, hog::Press::kShort, t + 5000);  // input restarts the wait
  t = ride_for(app, engine, 12, t + 5000);
  CHECK(app.mode() == hog::AppMode::kRide);
  CHECK_FALSE(app.power_off_requested());
  CHECK(engine.snapshot().state == hog::RideTimer::State::kRunning);
}

TEST_CASE("ui: Turn off? over End ride? or Discard? cancels back to the paused ride") {
  make_display();
  hog::MemStorage st;
  hog::Recorder rec{st, test_clock};
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark, 0, hog::default_pages(), &rec};
  const hog::Millis t = ride_for(app, engine, 10);
  press(app, hog::Key::kStart, hog::Press::kLong, t);
  REQUIRE(app.mode() == hog::AppMode::kEndPrompt);
  press(app, hog::Key::kPower, hog::Press::kLong, t);
  REQUIRE(app.mode() == hog::AppMode::kPowerConfirm);
  press(app, hog::Key::kStart, hog::Press::kShort, t);  // Cancel
  CHECK(app.mode() == hog::AppMode::kRide);
  CHECK(engine.snapshot().state == hog::RideTimer::State::kPaused);
  CHECK(st.exists(hog::Recorder::kCurrentFit));

  press(app, hog::Key::kStart, hog::Press::kLong, t);
  press(app, hog::Key::kLap, hog::Press::kShort, t);
  press(app, hog::Key::kStart, hog::Press::kShort, t);  // Discard
  REQUIRE(app.mode() == hog::AppMode::kDiscardConfirm);
  press(app, hog::Key::kPower, hog::Press::kLong, t);
  press(app, hog::Key::kLap, hog::Press::kLong, t);  // a long Lap cancels too
  CHECK(app.mode() == hog::AppMode::kRide);
  CHECK(engine.snapshot().state == hog::RideTimer::State::kPaused);
  CHECK(st.list("rides") == std::vector<std::string>{"current.fit"});  // still recording
  CHECK_FALSE(app.power_off_requested());
}

TEST_CASE("ui: the battery icon turns into a charging bolt while charging") {
  make_display();
  lv_obj_t* scr = lv_obj_create(nullptr);
  hog::StatusBar bar{scr};
  const hog::Palette& p = hog::palette(hog::ThemeMode::kLight);
  hog::RideSnapshot s;
  s.battery_pct = 71;
  bar.set(s, 0, p);
  CHECK(std::string(bar.battery_symbol()) == LV_SYMBOL_BATTERY_3);
  s.charging = true;
  bar.set(s, 0, p);
  CHECK(std::string(bar.battery_symbol()) == LV_SYMBOL_CHARGE);
  s.battery_pct = 5;  // low but charging: still the bolt
  bar.set(s, 0, p);
  CHECK(std::string(bar.battery_symbol()) == LV_SYMBOL_CHARGE);
  s.charging = false;  // unplugged
  bar.set(s, 0, p);
  CHECK(std::string(bar.battery_symbol()) == LV_SYMBOL_BATTERY_EMPTY);
  lv_obj_delete(scr);
}

TEST_CASE("ui: pausing shows a big Paused alert, resuming a big Resumed one, each for 2 s") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark};
  app.refresh();
  hog::RideScreen& screen = app.ride_screen();

  app.handle({hog::Key::kStart, hog::Press::kShort}, 0);  // start: no alert
  CHECK_FALSE(screen.state_alert_visible());
  app.handle({hog::Key::kStart, hog::Press::kShort}, 10000);  // pause
  REQUIRE(screen.state_alert_visible());
  CHECK(screen.state_alert_text() == "PAUSED");
  lv_refr_now(nullptr);  // draws the pause bars
  engine.tick(11000);
  app.tick(11000);
  CHECK(screen.state_alert_visible());
  engine.tick(12000);
  app.tick(12000);
  CHECK_FALSE(screen.state_alert_visible());

  app.handle({hog::Key::kStart, hog::Press::kShort}, 20000);  // resume
  REQUIRE(screen.state_alert_visible());
  CHECK(screen.state_alert_text() == "RESUMED");
  lv_refr_now(nullptr);  // draws the play triangle
  engine.tick(22000);
  app.tick(22000);
  CHECK_FALSE(screen.state_alert_visible());

  // Ending the ride pauses it for the Save/Discard question: no alert on the way there, and
  // Resume from the question shows the green one on the ride screen.
  app.handle({hog::Key::kStart, hog::Press::kLong}, 30000);
  REQUIRE(app.mode() == hog::AppMode::kEndPrompt);
  CHECK_FALSE(screen.state_alert_visible());
  app.handle({hog::Key::kLap, hog::Press::kShort}, 31000);  // Discard
  app.handle({hog::Key::kLap, hog::Press::kShort}, 31000);  // Resume
  app.handle({hog::Key::kStart, hog::Press::kShort}, 31000);
  REQUIRE(app.mode() == hog::AppMode::kRide);
  CHECK(screen.state_alert_visible());
  CHECK(screen.state_alert_text() == "RESUMED");
}

TEST_CASE("ui: auto-pause shows the Auto pause alert, riding on shows Resumed") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kLight};
  app.refresh();
  const hog::RideScreen& screen = app.ride_screen();
  const hog::LatLon origin{45.0, 7.0};
  double north = 0;
  auto second = [&](hog::Millis t, float speed) {
    hog::GnssFix f{};
    f.t = t;
    f.valid = true;
    north += speed;
    f.pos = hog::offset_north_m(origin, north);
    f.speed_mps = speed;
    f.hdop = 0.9f;
    f.sats = 12;
    engine.on_gnss(f);
    engine.tick(t);
    app.tick(t);
  };
  app.handle({hog::Key::kStart, hog::Press::kShort}, 0);
  hog::Millis t = 1000;
  for (; t <= 10000; t += 1000) second(t, 8.0f);
  CHECK_FALSE(screen.state_alert_visible());

  // Stopped: auto-pause after 3 s shows the alert, which goes 2 s later.
  bool shown = false;
  for (; engine.snapshot().state != hog::RideTimer::State::kAutoPaused && t <= 20000; t += 1000) {
    second(t, 0.0f);
  }
  REQUIRE(engine.snapshot().state == hog::RideTimer::State::kAutoPaused);
  shown = screen.state_alert_visible() && screen.state_alert_text() == "AUTO PAUSE";
  CHECK(shown);
  second(t += 1000, 0.0f);
  second(t += 1000, 0.0f);
  CHECK_FALSE(screen.state_alert_visible());

  second(t += 1000, 8.0f);  // riding again
  REQUIRE(engine.snapshot().state == hog::RideTimer::State::kRunning);
  CHECK(screen.state_alert_visible());
  CHECK(screen.state_alert_text() == "RESUMED");
}

TEST_CASE("ui: if saving fails on the way to switching off, the summary stays up") {
  make_display();
  class NoSave : public hog::MemStorage {
   public:
    bool write_atomic(std::string_view path, std::span<const std::uint8_t> data) override {
      if (path.find("current") == std::string_view::npos) return false;
      return MemStorage::write_atomic(path, data);
    }
  } st;
  hog::Recorder rec{st, test_clock};
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark, 0, hog::default_pages(), &rec};
  const hog::Millis t = ride_for(app, engine, 20);
  press(app, hog::Key::kPower, hog::Press::kLong, t);
  press(app, hog::Key::kPower, hog::Press::kLong, t);  // Save and turn off
  REQUIRE(app.mode() == hog::AppMode::kSummary);
  CHECK(app.summary_title() == "Ride not saved");
  CHECK_FALSE(app.power_off_requested());
  press(app, hog::Key::kPower, hog::Press::kLong, t);
  CHECK(app.choice_screen()->option_text(0) == "Turn off");  // the ride is closed now
  press(app, hog::Key::kPower, hog::Press::kLong, t);
  CHECK(app.power_off_requested());
}

namespace {

// One second of the app with the fake radio and updater moving one step on.
void wireless_second(hog::App& app, hog::FakeWifiRadio& radio, hog::FakeUpdater* up, hog::Millis& t) {
  radio.step();
  if (up != nullptr) up->step();
  t += 1000;
  app.tick(t);
  lv_refr_now(nullptr);
}

}  // namespace

TEST_CASE("ui: Wi-Fi lists networks, joins one with a typed password and remembers it") {
  make_display();
  hog::MemStorage st;
  hog::FakeWifiRadio radio;
  hog::WifiManager wifi{radio, &st};
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark};
  app.set_wireless(&wifi, nullptr);
  app.show_home();
  app.open_settings();
  CHECK(app.settings_screen()->value(6) == "Not set up");
  CHECK_FALSE(radio.powered);
  for (int i = 0; i < 6; ++i) press(app, hog::Key::kLap);
  press(app, hog::Key::kStart);  // Wi-Fi
  REQUIRE(app.mode() == hog::AppMode::kWifi);
  CHECK(radio.powered);
  CHECK(app.choice_screen()->subtitle() == "Looking for networks...");
  hog::Millis t = 0;
  wireless_second(app, radio, nullptr, t);
  const hog::ChoiceScreen* c = app.choice_screen();
  REQUIRE(c->option_count() == 5);  // three networks, Scan again, Close
  CHECK(c->option_text(0) == "Hog Barn");
  CHECK(c->option_detail(0) == "Strong signal");
  CHECK(c->option_detail(1) == "Open, good signal");
  CHECK(c->option_text(3) == "Scan again");

  press(app, hog::Key::kStart);  // Hog Barn: secured and not saved, so the keyboard
  REQUIRE(app.mode() == hog::AppMode::kPassword);
  REQUIRE(app.keyboard_screen() != nullptr);
  lv_refr_now(nullptr);
  app.type_password("oinkoinc");
  REQUIRE(app.mode() == hog::AppMode::kWifi);
  CHECK(app.choice_screen()->subtitle() == "Joining Hog Barn...");
  wireless_second(app, radio, nullptr, t);
  CHECK(app.choice_screen()->subtitle() == "Wrong password for Hog Barn");
  CHECK_FALSE(wifi.is_saved("Hog Barn"));

  press(app, hog::Key::kStart);  // Hog Barn again
  REQUIRE(app.mode() == hog::AppMode::kPassword);
  app.type_password("oinkoink");
  wireless_second(app, radio, nullptr, t);
  CHECK(app.choice_screen()->subtitle() == "Connected to Hog Barn");
  CHECK(app.choice_screen()->option_detail(0) == "Connected, strong signal");
  CHECK(wifi.is_saved("Hog Barn"));
  const auto file = st.read("wifi.json");
  REQUIRE(file);
  const auto saved = hog::parse_wifi_json(std::string(file->begin(), file->end()));
  REQUIRE(saved.size() == 1);
  CHECK(saved[0].ssid == "Hog Barn");
  CHECK(saved[0].password == "oinkoink");

  press(app, hog::Key::kLap, hog::Press::kLong);  // back to settings: still joined
  CHECK(app.mode() == hog::AppMode::kSettings);
  CHECK(app.settings_screen()->value(6) == "Hog Barn");
  CHECK(radio.powered);
  CHECK(app.settings_screen()->status_bar().wifi_shown());
  press(app, hog::Key::kLap, hog::Press::kLong);  // home: Wi-Fi off
  CHECK(app.mode() == hog::AppMode::kHome);
  CHECK_FALSE(radio.powered);
  CHECK_FALSE(app.home_screen()->status_bar().wifi_shown());
}

TEST_CASE("ui: the password page goes back on a long Lap and joins on Start") {
  make_display();
  hog::FakeWifiRadio radio;
  hog::WifiManager wifi{radio, nullptr};
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kLight};
  app.set_wireless(&wifi, nullptr);
  app.open_wifi();
  hog::Millis t = 0;
  wireless_second(app, radio, nullptr, t);
  press(app, hog::Key::kLap);
  press(app, hog::Key::kLap);  // Neighbours 5G
  press(app, hog::Key::kStart);
  REQUIRE(app.mode() == hog::AppMode::kPassword);
  press(app, hog::Key::kLap, hog::Press::kLong);
  CHECK(app.mode() == hog::AppMode::kWifi);
  CHECK(app.keyboard_screen() == nullptr);
  press(app, hog::Key::kStart);  // the highlight starts on the first network again
  REQUIRE(app.mode() == hog::AppMode::kPassword);
  press(app, hog::Key::kStart);  // an empty password: joining fails, nothing is saved
  CHECK(app.mode() == hog::AppMode::kWifi);
  wireless_second(app, radio, nullptr, t);
  CHECK(app.choice_screen()->subtitle() == "Wrong password for Hog Barn");
  CHECK(wifi.saved().empty());
  // Power still asks to switch off from here, and Cancel goes back to the ride screen under it.
  press(app, hog::Key::kPower, hog::Press::kLong);
  CHECK(app.mode() == hog::AppMode::kPowerConfirm);
}

TEST_CASE("ui: a saved network can be forgotten, and is joined again by itself") {
  make_display();
  hog::MemStorage st;
  const std::string json = hog::write_wifi_json({{"Hog Barn", "oinkoink"}});
  st.write_atomic("wifi.json", std::vector<std::uint8_t>(json.begin(), json.end()));
  hog::FakeWifiRadio radio;
  hog::WifiManager wifi{radio, &st};
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark};
  app.set_wireless(&wifi, nullptr);
  app.show_home();
  app.open_settings();
  CHECK(app.settings_screen()->value(6) == "Hog Barn");
  app.open_wifi();
  hog::Millis t = 0;
  wireless_second(app, radio, nullptr, t);  // the scan finds it and starts joining
  CHECK(app.choice_screen()->subtitle() == "Joining Hog Barn...");
  wireless_second(app, radio, nullptr, t);
  CHECK(app.choice_screen()->subtitle() == "Connected to Hog Barn");

  press(app, hog::Key::kStart);  // Hog Barn
  REQUIRE(app.mode() == hog::AppMode::kWifiNetwork);
  const hog::ChoiceScreen* c = app.choice_screen();
  CHECK(c->subtitle() == "Connected, 192.168.1.42");
  CHECK(c->option_text(c->selected()) == "Forget");
  press(app, hog::Key::kStart);
  CHECK(app.mode() == hog::AppMode::kWifi);
  CHECK_FALSE(wifi.is_saved("Hog Barn"));
  CHECK(radio.link().state == hog::WifiLinkState::kIdle);
  const auto file = st.read("wifi.json");
  REQUIRE(file);
  CHECK(hog::parse_wifi_json(std::string(file->begin(), file->end())).empty());
}

TEST_CASE("ui: Updates checks GitHub, downloads and offers a restart") {
  make_display();
  hog::MemStorage st;
  const std::string json = hog::write_wifi_json({{"Hog Barn", "oinkoink"}});
  st.write_atomic("wifi.json", std::vector<std::uint8_t>(json.begin(), json.end()));
  hog::FakeWifiRadio radio;
  hog::WifiManager wifi{radio, &st};
  hog::FakeUpdater up;
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark};
  app.set_wireless(&wifi, &up);
  app.show_home();
  app.open_settings();
  CHECK(app.settings_screen()->value(8) == "v0.4.0");
  for (int i = 0; i < 8; ++i) press(app, hog::Key::kLap);
  press(app, hog::Key::kStart);  // Updates
  REQUIRE(app.mode() == hog::AppMode::kUpdates);
  CHECK(app.choice_screen()->subtitle() == "Running v0.4.0, no Wi-Fi");
  hog::Millis t = 0;
  wireless_second(app, radio, &up, t);
  wireless_second(app, radio, &up, t);
  CHECK(app.choice_screen()->subtitle() == "Running v0.4.0, on Hog Barn");

  press(app, hog::Key::kStart);  // Check for update
  CHECK(app.choice_screen()->option_text(0) == "Checking...");
  wireless_second(app, radio, &up, t);
  CHECK(app.choice_screen()->option_text(0) == "Install v0.5.0");
  press(app, hog::Key::kStart);
  wireless_second(app, radio, &up, t);
  CHECK(app.choice_screen()->option_text(0) == "Downloading 50%");
  // Leaving mid-download keeps Wi-Fi on until it has finished.
  press(app, hog::Key::kLap, hog::Press::kLong);
  CHECK(app.mode() == hog::AppMode::kSettings);
  CHECK(radio.powered);
  wireless_second(app, radio, &up, t);
  CHECK(up.status().stage == hog::UpdateStage::kInstalled);
  CHECK(radio.powered);  // still in the settings
  app.open_updates();
  CHECK(app.choice_screen()->option_text(0) == "Restart now");
  CHECK(app.choice_screen()->option_detail(0) == "v0.5.0 is installed");
  press(app, hog::Key::kStart);
  CHECK(up.restarted);
}

TEST_CASE("ui: starting a ride stops a GitHub download and turns Wi-Fi off") {
  make_display();
  hog::MemStorage st;
  const std::string json = hog::write_wifi_json({{"Hog Barn", "oinkoink"}});
  st.write_atomic("wifi.json", std::vector<std::uint8_t>(json.begin(), json.end()));
  hog::FakeWifiRadio radio;
  hog::WifiManager wifi{radio, &st};
  hog::FakeUpdater up;
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark};
  app.set_wireless(&wifi, &up);
  app.show_home();
  app.open_settings();
  app.open_updates();
  hog::Millis t = 0;
  wireless_second(app, radio, &up, t);
  wireless_second(app, radio, &up, t);
  press(app, hog::Key::kStart);  // Check for update
  wireless_second(app, radio, &up, t);
  press(app, hog::Key::kStart);  // Install v0.5.0
  wireless_second(app, radio, &up, t);
  REQUIRE(up.status().stage == hog::UpdateStage::kDownloading);
  press(app, hog::Key::kLap, hog::Press::kLong);  // Settings
  press(app, hog::Key::kLap, hog::Press::kLong);  // Home
  REQUIRE(app.mode() == hog::AppMode::kHome);
  t += 1000;
  app.tick(t);
  CHECK(radio.powered);  // home still lets the download finish
  if (app.home_screen()->selected() != hog::HomeScreen::kRide) press(app, hog::Key::kLap);
  press(app, hog::Key::kStart);  // Ride
  REQUIRE(app.mode() == hog::AppMode::kRide);
  t += 1000;
  app.tick(t);
  CHECK(up.status().stage == hog::UpdateStage::kFailed);
  CHECK(up.status().message == "Download stopped for the ride");
  CHECK_FALSE(radio.powered);
}

TEST_CASE("ui: Updates without Wi-Fi goes to the Wi-Fi page; listening stops on leaving") {
  make_display();
  hog::FakeWifiRadio radio;
  hog::WifiManager wifi{radio, nullptr};
  hog::FakeUpdater up;
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark};
  app.set_wireless(&wifi, &up);
  app.open_updates();
  press(app, hog::Key::kLap);
  press(app, hog::Key::kStart);  // Send from computer, with no network joined
  CHECK(app.mode() == hog::AppMode::kWifi);

  hog::Millis t = 0;
  wireless_second(app, radio, &up, t);
  press(app, hog::Key::kLap);  // Cafe Velo is open: joined at once
  press(app, hog::Key::kStart);
  wireless_second(app, radio, &up, t);
  CHECK(app.choice_screen()->subtitle() == "Connected to Cafe Velo");
  app.open_updates();
  press(app, hog::Key::kLap);
  press(app, hog::Key::kStart);
  CHECK(up.status().stage == hog::UpdateStage::kListening);
  CHECK(app.choice_screen()->option_text(1) == "Waiting for computer");
  CHECK(app.choice_screen()->option_detail(1) == "push.py --host 192.168.1.42");
  press(app, hog::Key::kLap, hog::Press::kLong);
  CHECK(up.status().stage == hog::UpdateStage::kIdle);
  CHECK_FALSE(radio.powered);
}

TEST_CASE("ui: Send from computer while a saved network is still joining waits for it") {
  make_display();
  hog::MemStorage st;
  const std::string json = hog::write_wifi_json({{"Hog Barn", "oinkoink"}});
  st.write_atomic("wifi.json", std::vector<std::uint8_t>(json.begin(), json.end()));
  hog::FakeWifiRadio radio;
  hog::WifiManager wifi{radio, &st};
  hog::FakeUpdater up;
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark};
  app.set_wireless(&wifi, &up);
  app.show_home();
  app.open_settings();
  app.open_updates();
  press(app, hog::Key::kLap);
  press(app, hog::Key::kStart);  // straight away: the scan has not even finished
  CHECK(app.mode() == hog::AppMode::kUpdates);
  CHECK(app.choice_screen()->option_detail(1) == "Joining Wi-Fi first...");
  hog::Millis t = 0;
  wireless_second(app, radio, &up, t);  // scan done, joining
  CHECK(up.status().stage == hog::UpdateStage::kIdle);
  wireless_second(app, radio, &up, t);  // joined: now it listens
  CHECK(up.status().stage == hog::UpdateStage::kListening);
  CHECK(app.choice_screen()->option_text(1) == "Waiting for computer");
}

TEST_CASE("ui: with no saved network in range, Updates sends the rider to the Wi-Fi page") {
  make_display();
  hog::MemStorage st;
  const std::string json = hog::write_wifi_json({{"Far away", "12345678"}});
  st.write_atomic("wifi.json", std::vector<std::uint8_t>(json.begin(), json.end()));
  hog::FakeWifiRadio radio;
  hog::WifiManager wifi{radio, &st};
  hog::FakeUpdater up;
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark};
  app.set_wireless(&wifi, &up);
  app.open_updates();
  press(app, hog::Key::kStart);  // Check for update, while the scan runs
  CHECK(app.choice_screen()->option_detail(0) == "Joining Wi-Fi first...");
  hog::Millis t = 0;
  wireless_second(app, radio, &up, t);  // the scan finds no saved network
  CHECK(app.mode() == hog::AppMode::kWifi);
}

TEST_CASE("ui: the status bar shows Wi-Fi only while joined") {
  make_display();
  hog::FakeWifiRadio radio;
  hog::WifiManager wifi{radio, nullptr};
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark};
  app.set_wireless(&wifi, nullptr);
  app.show_home();
  app.open_settings();
  CHECK_FALSE(app.settings_screen()->status_bar().wifi_shown());
  app.open_wifi();
  hog::Millis t = 0;
  wireless_second(app, radio, nullptr, t);
  press(app, hog::Key::kLap);
  press(app, hog::Key::kStart);  // Cafe Velo, open
  wireless_second(app, radio, nullptr, t);
  CHECK(app.settings_screen()->status_bar().wifi_shown());
  CHECK(app.ride_screen().status_bar().wifi_shown());
}

TEST_CASE("ui: sensors pair from settings, connect, and can be forgotten") {
  make_display();
  hog::MemStorage st;
  hog::FakeBleCentral radio;
  hog::RideEngine engine{hog::UserProfile{}};
  hog::SensorManager sensors{radio, &st, engine};
  hog::App app{engine, hog::ThemeMode::kDark};
  app.set_sensors(&sensors);
  hog::Millis now = 0;
  auto run = [&](int seconds) {
    for (int i = 0; i < seconds * 10; ++i) {
      now += 100;
      sensors.poll(now);
      if (now % 1000 == 0) {
        engine.tick(now);
        app.tick(now);
      }
    }
  };
  app.show_home();
  app.open_settings();
  const hog::SettingsScreen* s = app.settings_screen();
  const int row = static_cast<int>(hog::SettingsItem::kSensors);
  CHECK(s->value(row) == "None paired");
  while (app.settings_screen()->selected() != row) press(app, hog::Key::kLap);
  press(app, hog::Key::kStart);
  REQUIRE(app.mode() == hog::AppMode::kSensors);
  const hog::SensorsScreen* page = app.sensors_screen();
  REQUIRE(page != nullptr);
  REQUIRE(page->count() == 1);  // only the "+"
  CHECK(page->name(0) == "Add sensor");
  CHECK(page->selected() == 0);
  CHECK(page->subtitle() == "None paired yet.");
  press(app, hog::Key::kStart);
  REQUIRE(app.mode() == hog::AppMode::kSensorSearch);
  CHECK(sensors.searching());
  CHECK(app.choice_screen()->option_text(0) == "Cancel");
  run(2);  // the sensors are heard and listed
  REQUIRE(app.mode() == hog::AppMode::kSensorSearch);
  const hog::ChoiceScreen* c = app.choice_screen();
  REQUIRE(c->option_count() == 4);
  CHECK(c->option_text(0) == "HRM-Dual:3F21");
  CHECK(c->option_detail(0) == "Heart rate, strong signal");
  CHECK(c->option_detail(1) == "Power, fair signal");
  CHECK(c->selected() == 3);  // still on Cancel
  lv_refr_now(nullptr);
  press(app, hog::Key::kLap);  // round to the strap
  press(app, hog::Key::kStart);
  REQUIRE(app.mode() == hog::AppMode::kSensors);
  CHECK_FALSE(sensors.searching());
  REQUIRE(app.sensors_screen()->count() == 2);
  CHECK(app.sensors_screen()->name(0) == "HRM-Dual:3F21");
  CHECK(app.sensors_screen()->status(0) == "Searching");
  run(2);
  page = app.sensors_screen();
  REQUIRE(page != nullptr);
  CHECK(page->status(0) == "90%");
  CHECK(page->subtitle() == "1 of 1 connected.");
  CHECK(page->selected() == 1);  // still on the "+" after the redraw
  lv_refr_now(nullptr);

  // Forget it: Keep is highlighted first.
  while (app.sensors_screen()->selected() != 0) press(app, hog::Key::kLap);
  press(app, hog::Key::kStart);
  REQUIRE(app.mode() == hog::AppMode::kSensorForget);
  CHECK(app.choice_screen()->selected() == 1);
  press(app, hog::Key::kStart);  // Keep
  REQUIRE(app.mode() == hog::AppMode::kSensors);
  CHECK(sensors.paired_count() == 1);
  CHECK(app.sensors_screen()->selected() == 0);  // back on the strap
  press(app, hog::Key::kStart);  // the strap again
  press(app, hog::Key::kLap);
  press(app, hog::Key::kStart);  // Forget
  CHECK(sensors.paired_count() == 0);
  REQUIRE(app.mode() == hog::AppMode::kSensors);
  CHECK(app.sensors_screen()->count() == 1);
  press(app, hog::Key::kLap, hog::Press::kLong);  // back to the settings
  REQUIRE(app.mode() == hog::AppMode::kSettings);
  CHECK(app.settings_screen()->value(row) == "None paired");
}

TEST_CASE("ui: the ride menu opens the sensors mid-ride, and the ride buttons still work") {
  make_display();
  hog::FakeBleCentral radio;
  hog::RideEngine engine{hog::UserProfile{}};
  hog::SensorManager sensors{radio, nullptr, engine};
  hog::App app{engine, hog::ThemeMode::kLight};
  app.set_sensors(&sensors);
  press(app, hog::Key::kStart);  // start riding
  app.open_ride_menu();
  REQUIRE(app.mode() == hog::AppMode::kRideMenu);
  CHECK(app.choice_screen()->option_detail(static_cast<int>(hog::RideMenuItem::kSensors)) ==
        "None paired");
  FakeFinger finger;
  lv_indev_t* indev = make_finger(finger);
  lv_refr_now(nullptr);
  tap(indev, finger, 120, 104 + 2 * (58 + 10) + 29);  // the third option, Sensors
  REQUIRE(app.mode() == hog::AppMode::kSensors);
  lv_indev_delete(indev);
  // A short Start pauses the ride as usual and closes the list.
  press(app, hog::Key::kStart);
  CHECK(app.mode() == hog::AppMode::kRide);
  CHECK(engine.snapshot().state == hog::RideTimer::State::kPaused);

  // Left open, the list closes by itself after 30 s.
  app.tick(1000);
  app.open_sensors();
  REQUIRE(app.mode() == hog::AppMode::kSensors);
  app.tick(30000);
  CHECK(app.mode() == hog::AppMode::kSensors);
  app.tick(31000);
  CHECK(app.mode() == hog::AppMode::kRide);
}

TEST_CASE("time: summer time in New York and Paris") {
  hog::LocalTime ny;
  ny.set_zone(hog::find_time_zone("America/New_York"));
  // 2026: summer time from Sunday 8 March 07:00 UTC to Sunday 1 November 06:00 UTC.
  CHECK(ny.offset_min(hog::unix_from_utc(2026, 3, 8, 6, 59, 59)) == -300);
  CHECK(ny.offset_min(hog::unix_from_utc(2026, 3, 8, 7, 0, 0)) == -240);
  CHECK(ny.offset_min(hog::unix_from_utc(2026, 11, 1, 5, 59, 59)) == -240);
  CHECK(ny.offset_min(hog::unix_from_utc(2026, 11, 1, 6, 0, 0)) == -300);
  CHECK(ny.clock(hog::unix_from_utc(2026, 12, 15, 20, 5, 0)) == "15:05");
  ny.set_24h(false);
  CHECK(ny.clock(hog::unix_from_utc(2026, 12, 15, 20, 5, 0)) == "3:05 PM");
  CHECK(ny.clock(hog::unix_from_utc(2026, 12, 15, 5, 0, 0)) == "12:00 AM");
  CHECK(ny.clock(hog::unix_from_utc(2026, 12, 15, 17, 0, 0)) == "12:00 PM");

  hog::LocalTime paris;
  paris.set_zone(hog::find_time_zone("Europe/Paris"));
  // 2026: last Sundays are 29 March and 25 October, at 01:00 UTC.
  CHECK(paris.offset_min(hog::unix_from_utc(2026, 3, 29, 0, 59, 59)) == 60);
  CHECK(paris.offset_min(hog::unix_from_utc(2026, 3, 29, 1, 0, 0)) == 120);
  CHECK(paris.offset_min(hog::unix_from_utc(2026, 10, 25, 1, 0, 0)) == 60);
  CHECK(hog::LocalTime{-270}.zone_label() == "UTC-4:30");
  CHECK(hog::LocalTime{60}.zone_label() == "UTC+1");
  CHECK(hog::find_time_zone("Nowhere") == nullptr);
}

TEST_CASE("ui: time zone list starts on the zone a fixed offset matches") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  engine.set_clock(hog::unix_from_utc(2026, 12, 15, 20, 5, 0), 0);
  engine.tick(0);
  hog::App app{engine, hog::ThemeMode::kDark, -300};  // what the phone writes for New York in winter
  app.show_home();
  app.open_date_time();
  press(app, hog::Key::kLap);
  press(app, hog::Key::kLap);
  press(app, hog::Key::kStart);  // Time zone
  REQUIRE(app.mode() == hog::AppMode::kTimeZone);
  CHECK(app.choice_screen()->selected() == 6);  // New York
}

TEST_CASE("ui: date and time page sets zone, 12/24 hours and automatic time") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  engine.set_clock(hog::unix_from_utc(2026, 12, 15, 20, 5, 0), 0);
  engine.tick(0);
  hog::App app{engine, hog::ThemeMode::kDark};
  std::vector<hog::DeviceSettings> saved;
  app.set_on_settings_changed([&](const hog::DeviceSettings& d) { saved.push_back(d); });
  app.show_home();
  app.open_settings();
  press(app, hog::Key::kLap);
  press(app, hog::Key::kLap);
  press(app, hog::Key::kLap);
  press(app, hog::Key::kLap);
  press(app, hog::Key::kStart);  // Date and time
  REQUIRE(app.mode() == hog::AppMode::kDateTime);
  const hog::SettingsScreen* dt = app.date_time_screen();
  REQUIRE(dt->row_count() == 4);
  CHECK(dt->value(0) == "GPS, no fix yet");
  CHECK(dt->value(1) == "20:05");
  CHECK(dt->value(2) == "UTC");
  CHECK(dt->value(3) == "24-hour");
  lv_refr_now(nullptr);

  press(app, hog::Key::kLap);
  press(app, hog::Key::kLap);
  press(app, hog::Key::kStart);  // Time zone
  REQUIRE(app.mode() == hog::AppMode::kTimeZone);
  CHECK(app.choice_screen()->option_text(6) == "New York");
  CHECK(app.choice_screen()->option_detail(6) == "UTC-5");
  lv_refr_now(nullptr);
  CHECK(app.choice_screen()->selected() == 8);  // UTC, as the clock is now
  for (int i = 0; i < 14; ++i) press(app, hog::Key::kLap);  // round to New York
  REQUIRE(app.choice_screen()->selected() == 6);
  press(app, hog::Key::kStart);
  REQUIRE(app.mode() == hog::AppMode::kDateTime);
  CHECK(app.date_time_screen()->value(2) == "New York");
  CHECK(app.date_time_screen()->value(1) == "15:05");
  REQUIRE_FALSE(saved.empty());
  CHECK(saved.back().time_zone == "America/New_York");

  press(app, hog::Key::kLap);
  press(app, hog::Key::kStart);  // Clock
  CHECK(app.date_time_screen()->value(3) == "12-hour");
  CHECK(app.date_time_screen()->value(1) == "3:05 PM");
  CHECK_FALSE(saved.back().clock_24h);

  press(app, hog::Key::kLap, hog::Press::kLong);  // back to Settings
  CHECK(app.mode() == hog::AppMode::kSettings);
  CHECK(app.settings_screen()->value(4) == "New York");
}

TEST_CASE("ui: setting the time by hand adjusts the unit clock and turns GPS time off") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  const std::int64_t rtc = hog::unix_from_utc(2026, 12, 15, 18, 46, 0);  // 79 min slow
  engine.set_clock(rtc, 0);
  engine.tick(0);
  hog::App app{engine, hog::ThemeMode::kLight};
  hog::DeviceSettings ds;
  ds.time_zone = "America/New_York";
  app.set_time_settings(ds);
  std::vector<hog::DeviceSettings> saved;
  app.set_on_settings_changed([&](const hog::DeviceSettings& d) { saved.push_back(d); });
  app.open_date_time();
  press(app, hog::Key::kLap);
  press(app, hog::Key::kStart);  // Set by hand
  REQUIRE(app.mode() == hog::AppMode::kSetTime);
  const hog::TimeEditScreen* ed = app.time_edit_screen();
  CHECK(ed->value(hog::TimeEditScreen::kHour) == 13);  // 18:46 UTC is 13:46 in New York
  CHECK(ed->value(hog::TimeEditScreen::kMinute) == 46);
  lv_refr_now(nullptr);

  // Lap to Hour, +2; Lap to Minute, +19: 15:05 local.
  for (int i = 0; i < 3; ++i) press(app, hog::Key::kLap);
  press(app, hog::Key::kStart);
  press(app, hog::Key::kStart);
  press(app, hog::Key::kLap);
  for (int i = 0; i < 19; ++i) press(app, hog::Key::kStart);
  CHECK(ed->value(hog::TimeEditScreen::kHour) == 15);
  CHECK(ed->value(hog::TimeEditScreen::kMinute) == 5);
  press(app, hog::Key::kLap);  // Save
  press(app, hog::Key::kStart);
  REQUIRE(app.mode() == hog::AppMode::kDateTime);
  CHECK(engine.snapshot().utc_s == hog::unix_from_utc(2026, 12, 15, 20, 5, 0));
  REQUIRE_FALSE(saved.empty());
  CHECK_FALSE(saved.back().time_auto);
  CHECK(saved.back().clock_adjust_s == 79 * 60);
  CHECK(app.date_time_screen()->value(0) == "Off");

  // GPS time is ignored while the time is set by hand...
  hog::GnssFix fix;
  fix.valid = true;
  fix.t = 1000;
  fix.utc_s = hog::unix_from_utc(2026, 12, 15, 20, 10, 0);
  engine.on_gnss(fix);
  engine.tick(1000);
  CHECK(engine.snapshot().utc_s == hog::unix_from_utc(2026, 12, 15, 20, 5, 1));
  // ...and wins again with automatic time, which also corrects the unit clock from it.
  press(app, hog::Key::kLap);
  press(app, hog::Key::kLap);
  press(app, hog::Key::kLap);
  press(app, hog::Key::kStart, hog::Press::kShort, 1000);  // Automatic time on
  engine.tick(1000);
  CHECK(engine.snapshot().utc_s == fix.utc_s);
  app.tick(1000);
  CHECK(saved.back().time_auto);
  CHECK(saved.back().clock_adjust_s == hog::unix_from_utc(2026, 12, 15, 20, 10, 0) - rtc - 1);
}

TEST_CASE("ui: tapping - and + and Save on the time page") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  engine.set_clock(hog::unix_from_utc(2027, 1, 31, 10, 0, 0), 0);
  engine.tick(0);
  hog::App app{engine, hog::ThemeMode::kDark};
  app.open_date_time();
  press(app, hog::Key::kLap);
  press(app, hog::Key::kStart);
  REQUIRE(app.mode() == hog::AppMode::kSetTime);
  lv_refr_now(nullptr);
  FakeFinger finger;
  lv_indev_t* indev = make_finger(finger);
  // Month row (second, y 58 + 40): + makes 31 January into 28 February.
  tap(indev, finger, 240 - 12 - 20, 58 + 40 + 18);
  CHECK(app.time_edit_screen()->value(hog::TimeEditScreen::kMonth) == 2);
  CHECK(app.time_edit_screen()->value(hog::TimeEditScreen::kDay) == 28);
  tap(indev, finger, 12 + 64 + 20, 58 + 18);  // Day -
  CHECK(app.time_edit_screen()->value(hog::TimeEditScreen::kDay) == 27);
  tap(indev, finger, 180, 58 + 5 * 40 + 4 + 20);  // Save
  CHECK(app.mode() == hog::AppMode::kDateTime);
  CHECK(engine.snapshot().utc_s == hog::unix_from_utc(2027, 2, 27, 10, 0, 0));
  lv_indev_delete(indev);
}

TEST_CASE("ui: USB drive mode from settings, then Done gives the storage back") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark};
  int entered = 0, left = 0;
  bool ok = false;
  app.set_usb_drive([&] { ++entered; return ok; }, [&] { ++left; });
  app.show_home();
  app.open_settings();
  const int row = static_cast<int>(hog::SettingsItem::kUsbDrive);
  CHECK(app.settings_screen()->value(row) == "Copy maps");
  for (int i = 0; i < row; ++i) press(app, hog::Key::kLap);
  press(app, hog::Key::kStart);  // the USB storage could not start
  CHECK(entered == 1);
  CHECK(app.mode() == hog::AppMode::kSettings);
  CHECK(app.settings_screen()->value(row) == "Failed");
  ok = true;
  press(app, hog::Key::kStart);
  CHECK(entered == 2);
  REQUIRE(app.mode() == hog::AppMode::kUsbDrive);
  REQUIRE(app.choice_screen() != nullptr);
  lv_refr_now(nullptr);
  press(app, hog::Key::kStart);  // Done
  CHECK(left == 1);
}

namespace {

// Runs each drawing on a thread of its own, joined by finish().
struct ThreadWorker final : hog::MapWorker {
  std::thread t;
  int jobs = 0;
  bool run(void (*job)(void*), void* ctx) override {
    ++jobs;
    t = std::thread(job, ctx);
    return true;
  }
  void finish() {
    if (t.joinable()) t.join();
  }
};

hog::MemoryMapSource& street_map() {
  static hog::MemoryMapSource m;
  if (m.size() == 0) {
    m.add(hog::MapFeature::kResidential, "Main Street", {{42.355, -71.06}, {42.365, -71.06}});
    m.add(hog::MapFeature::kResidential, "Cross Street", {{42.36, -71.07}, {42.36, -71.05}});
  }
  return m;
}

}  // namespace

TEST_CASE("ui: streets are drawn on the map worker and shown when ready") {
  make_display();
  hog::set_map_source(&street_map());
  lv_obj_t* parent = lv_obj_create(lv_screen_active());
  lv_obj_set_size(parent, 240, 260);
  lv_obj_t* credit = lv_label_create(parent);
  const hog::LatLon rider{42.36, -71.06};
  const double ppm = 0.5;

  // Without a worker the streets are drawn in place.
  {
    hog::MapLayer layer(parent, 240, 230);
    layer.set_credit(credit);
    CHECK(layer.show(rider, 0, ppm, 120, 170, true));
    CHECK(layer.renders() == 1);
    CHECK(!lv_obj_is_hidden(credit));
  }

  ThreadWorker worker;
  hog::set_map_worker(&worker);
  {
    hog::MapLayer layer(parent, 240, 230);
    layer.set_credit(credit);
    CHECK(!layer.show(rider, 0, ppm, 120, 170, true));  // nothing to show until it is drawn
    CHECK(worker.jobs == 1);
    CHECK(layer.renders() == 0);
    CHECK(lv_obj_is_hidden(credit));
    // Asking again while it draws starts nothing new.
    layer.show(rider, 0, ppm, 120, 170, true);
    CHECK(worker.jobs == 1);
    worker.finish();
    hog::map_wait_idle();
    lv_tick_inc(50);
    lv_timer_handler();  // the layer's timer puts the drawing on screen
    CHECK(layer.renders() == 1);
    CHECK(!lv_obj_is_hidden(credit));

    // Riding on 20 m (10 px): the old image moves with the rider while the next one draws.
    const hog::LatLon on{42.36 + 20 / 111195.0, -71.06};
    CHECK(layer.show(on, 0, ppm, 120, 170, true));
    CHECK(worker.jobs == 2);
    worker.finish();
    lv_tick_inc(50);
    lv_timer_handler();
    CHECK(layer.renders() == 2);
    // A small move reuses the image without drawing.
    CHECK(layer.show({on.lat_deg + 4 / 111195.0, on.lon_deg}, 0, ppm, 120, 170, true));
    CHECK(worker.jobs == 2);

    // A new scale is not shown stretched: hidden until drawn again.
    CHECK(!layer.show(on, 0, ppm * 2, 120, 170, true));
    CHECK(worker.jobs == 3);
    worker.finish();
  }  // the layer waits for its drawing before it goes
  hog::set_map_worker(nullptr);

  // A layer whose screen went first, then a new one in its place.
  {
    auto layer = std::make_unique<hog::MapLayer>(parent, 240, 230);
    layer->show(rider, 0, ppm, 120, 170, true);
    lv_refr_now(nullptr);
    lv_obj_delete(parent);
    layer.reset();
    parent = lv_obj_create(lv_screen_active());
    lv_obj_set_size(parent, 240, 260);
    hog::MapLayer again(parent, 240, 230);
    CHECK(again.show(rider, 0, ppm, 120, 170, true));
    lv_refr_now(nullptr);
  }
  hog::set_map_source(nullptr);
  lv_obj_delete(parent);
}

TEST_CASE("ui: the sensors page shows a symbol per sensor, and taps work") {
  make_display();
  hog::MemStorage st;
  hog::FakeBleCentral radio;
  hog::RideEngine engine{hog::UserProfile{}};
  hog::SensorManager sensors{radio, &st, engine};
  sensors.start_search();
  for (hog::Millis t = 100; t <= 300; t += 100) sensors.poll(t);
  for (std::size_t d = 0; d < 3; ++d) REQUIRE(sensors.pair(radio.devices()[d].address));
  sensors.stop_search();
  hog::App app{engine, hog::ThemeMode::kLight};
  app.set_sensors(&sensors);
  app.show_home();
  app.open_settings();
  app.open_sensors();
  const hog::SensorsScreen* page = app.sensors_screen();
  REQUIRE(page != nullptr);
  REQUIRE(page->count() == 4);
  CHECK(page->name(1) == "4iiii 77050");
  CHECK(page->name(3) == "Add sensor");
  CHECK(page->status(3).empty());
  CHECK(page->selected() == 3);
  lv_refr_now(nullptr);
  FakeFinger finger;
  lv_indev_t* indev = make_finger(finger);
  // The second symbol (power): cells are 72 wide from x 12, the disc 6 px into the cell at y 96.
  tap(indev, finger, 12 + 72 + 36, 96 + 6 + 26);
  REQUIRE(app.mode() == hog::AppMode::kSensorForget);
  CHECK(app.choice_screen()->subtitle() == "4iiii 77050");
  press(app, hog::Key::kStart);  // Keep
  REQUIRE(app.mode() == hog::AppMode::kSensors);
  CHECK(app.sensors_screen()->selected() == 1);
  lv_refr_now(nullptr);
  tap(indev, finger, 40, 42);  // the arrow by the title
  CHECK(app.mode() == hog::AppMode::kSettings);
  lv_indev_delete(indev);
}

TEST_CASE("ui: Power press sleeps the display and the next press only wakes it") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark};
  FakeBacklight light;
  app.set_backlight(&light, 60);
  app.handle({hog::Key::kStart, hog::Press::kShort}, 1000);  // start a ride
  REQUIRE(engine.snapshot().state == hog::RideTimer::State::kRunning);

  app.handle({hog::Key::kPower, hog::Press::kShort}, 2000);
  CHECK(app.asleep());
  CHECK(light.set.back() == 0);

  // Start on a dark screen wakes it and does not pause the ride.
  app.handle({hog::Key::kStart, hog::Press::kShort}, 3000);
  CHECK_FALSE(app.asleep());
  CHECK(light.set.back() == 60);
  CHECK(engine.snapshot().state == hog::RideTimer::State::kRunning);

  // During a ride the display stays on, however long nothing is pressed.
  lv_tick_inc(5 * 60000);
  app.tick(3000 + 5 * 60000);
  CHECK_FALSE(app.asleep());

  // A Power hold on a dark screen still asks to turn off.
  app.handle({hog::Key::kPower, hog::Press::kShort}, 400000);
  REQUIRE(app.asleep());
  app.handle({hog::Key::kPower, hog::Press::kLong}, 401000);
  CHECK_FALSE(app.asleep());
  CHECK(app.mode() == hog::AppMode::kPowerConfirm);
}

TEST_CASE("ui: display sleeps after a minute without input when no ride is running") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark};
  FakeBacklight light;
  app.set_backlight(&light, 80);
  FakeFinger finger;
  lv_indev_t* indev = make_finger(finger);
  app.show_home();
  app.tick(0);
  lv_tick_inc(59000);
  app.tick(59000);
  CHECK_FALSE(app.asleep());
  app.handle({hog::Key::kLap, hog::Press::kShort}, 59000);  // a press starts the minute again
  lv_tick_inc(30000);
  app.tick(89000);
  CHECK_FALSE(app.asleep());
  lv_tick_inc(31000);
  app.tick(120000);
  CHECK(app.asleep());
  CHECK(light.set.back() == 0);
  CHECK(app.mode() == hog::AppMode::kHome);

  // A tap on the dark screen only wakes it: tapping where Settings is does not open it.
  tap(indev, finger, 120, 244);
  CHECK_FALSE(app.asleep());
  CHECK(light.set.back() == 80);
  CHECK(app.mode() == hog::AppMode::kHome);
  tap(indev, finger, 120, 244);  // awake, the same tap opens Settings
  CHECK(app.mode() == hog::AppMode::kSettings);

  // A button wakes it as before.
  app.handle({hog::Key::kPower, hog::Press::kShort}, 130000);
  REQUIRE(app.asleep());
  app.handle({hog::Key::kLap, hog::Press::kShort}, 131000);
  CHECK_FALSE(app.asleep());
  CHECK(app.mode() == hog::AppMode::kSettings);
  lv_indev_delete(indev);
}

TEST_CASE("ui: a tap that woke the home screen does not put out a ride started by touch") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark};
  FakeBacklight light;
  app.set_backlight(&light, 60);
  FakeFinger finger;
  lv_indev_t* indev = make_finger(finger);
  app.show_home();
  app.tick(0);
  app.handle({hog::Key::kPower, hog::Press::kShort}, 1000);
  REQUIRE(app.asleep());
  tap(indev, finger, 120, 160);
  REQUIRE_FALSE(app.asleep());
  app.tick(2000);
  engine.start(2500);  // as a route's Navigate does, with no button pressed
  lv_tick_inc(5 * 60000);
  app.tick(2500 + 5 * 60000);
  CHECK(engine.snapshot().state == hog::RideTimer::State::kRunning);
  CHECK_FALSE(app.asleep());
  lv_indev_delete(indev);
}

TEST_CASE("ui: a tap wakes the display during a ride, which goes dark again a minute later") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark};
  FakeBacklight light;
  app.set_backlight(&light, 60);
  FakeFinger finger;
  lv_indev_t* indev = make_finger(finger);
  app.handle({hog::Key::kStart, hog::Press::kShort}, 1000);  // ride running
  REQUIRE(engine.snapshot().state == hog::RideTimer::State::kRunning);
  const int page = app.ride_screen().page_index();
  app.handle({hog::Key::kPower, hog::Press::kShort}, 2000);
  REQUIRE(app.asleep());

  // A swipe on the dark screen wakes it but turns no page; the ride goes on.
  finger.x = 200;
  finger.y = 160;
  finger.down = true;
  lv_indev_read(indev);
  for (int i = 0; i < 6; ++i) {
    lv_tick_inc(20);
    finger.x -= 30;
    lv_indev_read(indev);
  }
  finger.down = false;
  lv_indev_read(indev);
  lv_timer_handler();
  CHECK_FALSE(app.asleep());
  CHECK(light.set.back() == 60);
  CHECK(app.ride_screen().page_index() == page);
  CHECK(engine.snapshot().state == hog::RideTimer::State::kRunning);

  // A swipe down from the top of a dark screen wakes it and opens no ride menu.
  app.handle({hog::Key::kPower, hog::Press::kShort}, 2500);
  REQUIRE(app.asleep());
  finger.x = 120;
  finger.y = 4;
  finger.down = true;
  lv_indev_read(indev);
  for (int i = 0; i < 6; ++i) {
    lv_tick_inc(20);
    finger.y += 30;
    lv_indev_read(indev);
  }
  finger.down = false;
  lv_indev_read(indev);
  lv_timer_handler();
  CHECK_FALSE(app.asleep());
  CHECK(app.mode() == hog::AppMode::kRide);

  // Woken by a touch (rain, a glove), it goes dark again after a minute without input.
  lv_tick_inc(59000);
  app.tick(62000);
  CHECK_FALSE(app.asleep());
  lv_tick_inc(2000);
  app.tick(64000);
  CHECK(app.asleep());

  // Tap again, then press a button: lit for the rest of the ride, as a button wake always was.
  tap(indev, finger, 120, 160);
  REQUIRE_FALSE(app.asleep());
  app.handle({hog::Key::kLap, hog::Press::kShort}, 65000);
  lv_tick_inc(5 * 60000);
  app.tick(65000 + 5 * 60000);
  CHECK_FALSE(app.asleep());
  lv_indev_delete(indev);
}

TEST_CASE("ui: Power tap with Turn off? open, then a hold, asks again and does not turn off") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark};
  app.handle({hog::Key::kStart, hog::Press::kShort}, 1000);  // ride running
  app.handle({hog::Key::kPower, hog::Press::kLong}, 2000);
  REQUIRE(app.mode() == hog::AppMode::kPowerConfirm);
  app.handle({hog::Key::kPower, hog::Press::kShort}, 3000);  // sleep: the question closes
  CHECK(app.asleep());
  CHECK(app.mode() == hog::AppMode::kRide);
  app.handle({hog::Key::kPower, hog::Press::kLong}, 4000);  // wakes and asks again
  CHECK_FALSE(app.asleep());
  CHECK(app.mode() == hog::AppMode::kPowerConfirm);
  CHECK_FALSE(app.power_off_requested());
  app.handle({hog::Key::kPower, hog::Press::kLong}, 5000);  // the answer, on a lit screen
  CHECK(app.power_off_requested());
}

TEST_CASE("ui: a turn cue lights a sleeping display for a while") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  engine.set_route(nav_route());
  hog::App app{engine, hog::ThemeMode::kDark};
  hog::Replay r = nav_replay();
  nav_ride(app, engine, r, 0, 0);  // starts the ride
  app.handle({hog::Key::kPower, hog::Press::kShort}, 500);
  REQUIRE(app.asleep());
  int woke_at = -1;
  for (int s = 1; s <= 560 && woke_at < 0; ++s) {
    nav_ride(app, engine, r, s, s);
    if (!app.asleep()) woke_at = s;
  }
  REQUIRE(woke_at > 0);  // the first turn cue
  CHECK(woke_at > 500);   // about 200 m before the first right
  nav_ride(app, engine, r, woke_at + 1, woke_at + 14);
  CHECK_FALSE(app.asleep());
  nav_ride(app, engine, r, woke_at + 15, woke_at + 15);
  CHECK(app.asleep());  // dark again, as the rider left it
}

namespace {

// Holds a finger at (x, y) for `ms`, then lifts it and lets LVGL run what that queued.
void hold(lv_indev_t* indev, FakeFinger& f, int32_t x, int32_t y, int ms = 600) {
  f.x = x;
  f.y = y;
  f.down = true;
  lv_indev_read(indev);
  for (int t = 0; t < ms; t += 50) {
    lv_tick_inc(50);
    lv_indev_read(indev);
  }
  f.down = false;
  lv_indev_read(indev);
  lv_tick_inc(10);
  lv_timer_handler();
}

}  // namespace

TEST_CASE("ui: page editor picks a field, its zone colour and a layout, and saves on Done") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark};
  std::vector<std::vector<hog::PageConfig>> saved;
  app.set_on_pages_changed([&](const std::vector<hog::PageConfig>& c) { saved.push_back(c); });
  app.open_page_editor(0);
  REQUIRE(app.mode() == hog::AppMode::kPageEdit);
  hog::PageEditor* ed = app.page_editor();
  REQUIRE(ed != nullptr);
  CHECK(ed->view() == hog::PageEditor::View::kPage);
  lv_refr_now(nullptr);

  // Field 3 of RIDE is heart rate, with the gauge.
  REQUIRE(ed->configs()[0].fields[2] == hog::FieldId::kHeartRate);
  CHECK(ed->configs()[0].styles[2] == hog::ZoneStyle::kGauge);
  ed->open_field(2);
  CHECK(ed->view() == hog::PageEditor::View::kPicker);
  lv_refr_now(nullptr);
  ed->open_zone_style();
  CHECK(ed->view() == hog::PageEditor::View::kZoneStyle);
  lv_refr_now(nullptr);
  ed->pick_style(hog::ZoneStyle::kFill, false);
  CHECK(ed->view() == hog::PageEditor::View::kPage);
  CHECK(ed->configs()[0].styles[2] == hog::ZoneStyle::kFill);
  CHECK(ed->configs()[3].styles[4] == hog::ZoneStyle::kGauge);  // CLIMB's heart rate is untouched

  // "Use on all": every heart rate and power field; the gauge stays off power.
  ed->open_field(1);
  ed->open_zone_style();
  ed->pick_style(hog::ZoneStyle::kNumber, true);
  for (const auto& c : ed->configs()) {
    for (std::size_t i = 0; i < c.fields.size(); ++i) {
      if (hog::field_zone_kind(c.fields[i]) != hog::ZoneKind::kNone) CHECK(c.styles[i] == hog::ZoneStyle::kNumber);
    }
  }
  ed->open_field(2);
  ed->open_zone_style();
  ed->pick_style(hog::ZoneStyle::kGauge, true);
  CHECK(ed->configs()[0].styles[1] == hog::ZoneStyle::kNumber);  // power keeps Number
  CHECK(ed->configs()[0].styles[2] == hog::ZoneStyle::kGauge);
  CHECK(ed->configs()[3].styles[4] == hog::ZoneStyle::kGauge);

  // A new metric takes its own default zone colour.
  ed->open_field(0);
  ed->pick_field(hog::FieldId::kPower10s);
  CHECK(ed->configs()[0].fields[0] == hog::FieldId::kPower10s);
  CHECK(ed->configs()[0].styles[0] == hog::ZoneStyle::kBar);

  // A smaller layout keeps the first fields; a bigger one fills the new slots.
  ed->open_layout();
  CHECK(ed->view() == hog::PageEditor::View::kLayout);
  lv_refr_now(nullptr);
  ed->pick_layout("grid_4");
  REQUIRE(ed->configs()[0].fields.size() == 4);
  CHECK(ed->configs()[0].fields[2] == hog::FieldId::kHeartRate);
  ed->pick_layout("hero_6");
  REQUIRE(ed->configs()[0].fields.size() == 7);
  CHECK(ed->configs()[0].styles.size() == 7);
  lv_refr_now(nullptr);

  CHECK(saved.empty());
  ed->done();
  CHECK(app.mode() == hog::AppMode::kRide);
  REQUIRE(saved.size() == 1);
  CHECK(saved[0][0].layout_key == "hero_6");
  CHECK(app.page_configs()[0].fields[0] == hog::FieldId::kPower10s);
  CHECK(app.ride_screen().page_count() == 5);
  lv_refr_now(nullptr);
}

TEST_CASE("ui: page editor hides, adds and deletes screens, and keeps one shown") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark};
  {
    auto c = app.page_configs();
    c.erase(c.begin() + 1);  // the four data pages
    app.set_page_configs(c);
  }
  app.open_page_editor(0);
  hog::PageEditor* ed = app.page_editor();
  REQUIRE(ed->configs().size() == 4);
  ed->toggle_visible();
  CHECK_FALSE(ed->configs()[0].visible);
  ed->add_page();
  REQUIRE(ed->configs().size() == 5);
  CHECK(ed->index() == 1);
  CHECK(ed->configs()[1].name == "PAGE 5");
  ed->delete_page();
  CHECK(ed->configs().size() == 4);
  // Hide all but the last: the last can't be hidden.
  for (int i = 1; i < 3; ++i) {
    ed->show_page(i);
    ed->toggle_visible();
  }
  ed->show_page(3);
  CHECK_FALSE(ed->can_hide());
  ed->toggle_visible();
  CHECK(ed->configs()[3].visible);
  lv_refr_now(nullptr);
  ed->done();
  CHECK(app.ride_screen().page_count() == 1);
  // Nothing changed: Done saves nothing.
  int saves = 0;
  app.set_on_pages_changed([&](const std::vector<hog::PageConfig>&) { ++saves; });
  app.open_page_editor(3);
  app.page_editor()->done();
  CHECK(saves == 0);
}

TEST_CASE("ui: holding a field opens the editor on that screen; mid-ride the buttons stay on the ride") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark};
  app.refresh();
  lv_refr_now(nullptr);
  FakeFinger finger;
  lv_indev_t* indev = make_finger(finger);
  swipe(indev, finger, 200, 40);  // POWER
  REQUIRE(app.ride_screen().page_index() == 1);
  hold(indev, finger, 120, 200);
  REQUIRE(app.mode() == hog::AppMode::kPageEdit);
  CHECK(app.page_editor()->index() == 1);
  press(app, hog::Key::kLap, hog::Press::kLong);  // back: done
  lv_timer_handler();
  CHECK(app.mode() == hog::AppMode::kRide);

  // From the ride menu, mid-ride.
  hog::Millis t = ride_for(app, engine, 5);
  app.open_ride_menu();
  lv_refr_now(nullptr);
  tap(indev, finger, 120, 104 + 29);  // Edit this screen
  REQUIRE(app.mode() == hog::AppMode::kPageEdit);
  CHECK(app.page_editor()->index() == 1);
  press(app, hog::Key::kStart, hog::Press::kLong, t);  // must not end the ride
  CHECK(app.mode() == hog::AppMode::kPageEdit);
  CHECK(engine.snapshot().state == hog::RideTimer::State::kRunning);
  const int lap = engine.snapshot().lap_number;
  press(app, hog::Key::kLap, hog::Press::kShort, t);  // laps, and closes the editor
  CHECK(app.mode() == hog::AppMode::kRide);
  CHECK(engine.snapshot().lap_number == lap + 1);
  // A hold mid-ride does nothing: a glove on the screen must not open the editor.
  hold(indev, finger, 120, 200);
  CHECK(app.mode() == hog::AppMode::kRide);
  lv_indev_delete(indev);
}

TEST_CASE("ui: Settings > Zones sets FTP and max heart rate, and saves them") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark};
  std::vector<hog::DeviceSettings> saved;
  app.set_on_settings_changed([&](const hog::DeviceSettings& d) { saved.push_back(d); });
  app.show_home();
  app.open_settings();
  for (int i = 0; i < 3; ++i) press(app, hog::Key::kLap);
  press(app, hog::Key::kStart);  // Zones
  REQUIRE(app.mode() == hog::AppMode::kZones);
  hog::ZonesScreen* z = app.zones_screen();
  CHECK(z->ftp_w() == 250);
  const int hr = z->max_hr();
  lv_refr_now(nullptr);
  press(app, hog::Key::kStart);  // FTP +
  press(app, hog::Key::kStart);
  CHECK(z->ftp_w() == 260);
  press(app, hog::Key::kLap);  // max HR -
  press(app, hog::Key::kStart);
  CHECK(z->max_hr() == hr - 1);
  z->step_ftp(-1000);
  CHECK(z->ftp_w() == hog::ZonesScreen::kMinFtp);
  z->step_ftp(1);
  lv_refr_now(nullptr);
  CHECK(saved.empty());
  press(app, hog::Key::kLap, hog::Press::kLong);  // back
  lv_timer_handler();
  CHECK(app.mode() == hog::AppMode::kSettings);
  CHECK(engine.profile().ftp_w == doctest::Approx(55));
  CHECK(engine.profile().max_hr == hr - 1);
  REQUIRE(saved.size() == 1);
  CHECK(saved[0].ftp_w == 55.0f);
  CHECK(saved[0].max_hr == hr - 1);
  CHECK(app.settings_screen()->value(static_cast<int>(hog::SettingsItem::kZones)) == "FTP 55 W");
}

TEST_CASE("ui: a hold after a slow swipe, or near the top, does not open the editor") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark};
  app.refresh();
  lv_refr_now(nullptr);
  FakeFinger f;
  lv_indev_t* indev = make_finger(f);
  // Slow swipe left, the finger kept down well past the long-press time.
  f.x = 200;
  f.y = 160;
  f.down = true;
  lv_indev_read(indev);
  for (int32_t x = 200; x > 40; x -= 20) {
    f.x = x - 20;
    lv_tick_inc(50);
    lv_indev_read(indev);
  }
  for (int i = 0; i < 12; ++i) {
    lv_tick_inc(50);
    lv_indev_read(indev);
  }
  f.down = false;
  lv_indev_read(indev);
  lv_tick_inc(10);
  lv_timer_handler();
  CHECK(app.ride_screen().page_index() == 1);
  CHECK(app.mode() == hog::AppMode::kRide);
  // A finger resting in the pull-down zone, under the status bar.
  hold(indev, f, 120, 40);
  CHECK(app.mode() == hog::AppMode::kRide);
  // Lower down it is a hold on the page.
  hold(indev, f, 120, 200);
  CHECK(app.mode() == hog::AppMode::kPageEdit);
  lv_indev_delete(indev);
}

TEST_CASE("ui: with a route loaded, the automatic map page follows the pages edited") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark};
  hog::RideScreen& rs = app.ride_screen();
  std::vector<hog::PageLayout> pages = hog::default_pages();
  pages.erase(pages.begin() + 1);  // no map page of the rider's own
  rs.set_route_loaded(true);
  rs.set_pages(pages, -1);
  CHECK(rs.page_count() == 5);  // the automatic MAP page first
  CHECK(rs.page_kind() == hog::PageKind::kMap);
  // A map page of the rider's own: no automatic one.
  pages.push_back(hog::default_map_page());
  rs.set_pages(pages, -1);
  CHECK(rs.page_count() == 5);
  // Hidden again: the automatic one is back.
  pages.pop_back();
  rs.set_pages(pages, -1);
  CHECK(rs.page_count() == 5);
  CHECK(rs.page_kind() == hog::PageKind::kMap);
  // No route: no automatic map.
  rs.set_route_loaded(false);
  rs.set_pages(pages, -1);
  CHECK(rs.page_count() == 4);
}

TEST_CASE("ui: a route loading brings up the rider's own map page") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark};
  CHECK(app.ride_screen().page_count() == 5);
  CHECK(app.ride_screen().page_index() == 0);
  engine.set_route(nav_route());
  app.tick(0);
  CHECK(app.ride_screen().page_count() == 5);  // no second map page
  CHECK(app.ride_screen().page_index() == 1);
  CHECK(app.ride_screen().page_kind() == hog::PageKind::kMap);
  app.ride_screen().prev_page();
  app.tick(1000);  // the same route: the rider stays where they went
  CHECK(app.ride_screen().page_index() == 0);
}

TEST_CASE("ui: a data screen can become a map from Layout, and back") {
  make_display();
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark};
  {
    auto c = app.page_configs();
    c.erase(c.begin() + 1);  // as saved by v0.2.0: no MAP screen
    app.set_page_configs(c);
  }
  app.open_page_editor(3);  // TIME
  hog::PageEditor* ed = app.page_editor();
  ed->open_layout();
  lv_refr_now(nullptr);
  ed->pick_layout("map_4");
  CHECK(ed->configs()[3].kind == hog::PageKind::kMap);
  CHECK(ed->configs()[3].layout_key == "map_4");
  CHECK(ed->configs()[3].fields.size() == 4);
  lv_refr_now(nullptr);
  ed->pick_layout("grid_4");
  CHECK(ed->configs()[3].kind == hog::PageKind::kData);
  ed->pick_layout("map_2");
  CHECK(ed->configs()[3].fields.size() == 2);
  // Elevation and climb layouts are not offered from here.
  ed->pick_layout("climb_2");
  CHECK(ed->configs()[3].kind == hog::PageKind::kMap);
  ed->done();
  CHECK(app.ride_screen().page_index() == 3);  // the edited screen, now a map
  CHECK(app.ride_screen().page_kind() == hog::PageKind::kMap);
}

TEST_CASE("splash: every frame decodes and the wave counts its loops") {
  make_display();
  // The frames are RLE compressed I8 images: they decode only with LV_USE_RLE and
  // LV_BIN_DECODER_RAM_LOAD, and need about 175 KB from LVGL's heap while drawn.
  REQUIRE(hog::SplashScreen::frame_count() == 30);
  CHECK(hog::SplashScreen::loop_ms() == 3000);
  {
    // Each frame drawn: plenty of the picture's pixels differ from the background.
    hog::SplashScreen splash{hog::ThemeMode::kLight, "v1.2.3"};
    for (int i = 0; i < hog::SplashScreen::frame_count(); ++i) {
      splash.show_frame(i);
      lv_draw_buf_t* shot = lv_snapshot_take(splash.root(), LV_COLOR_FORMAT_RGB565);
      REQUIRE(shot != nullptr);
      int drawn = 0;
      for (std::uint32_t y = 0; y < 150; ++y) {
        const auto* row = reinterpret_cast<const std::uint16_t*>(shot->data + y * shot->header.stride);
        for (std::uint32_t x = 0; x < 240; ++x) drawn += row[x] != 0xFFFF;
      }
      lv_draw_buf_destroy(shot);
      CHECK_MESSAGE(drawn > 240 * 150 / 4, "frame ", i);
    }
  }

  lv_obj_t* before = lv_screen_active();
  {
    hog::SplashScreen splash{hog::ThemeMode::kDark, "v1.2.3"};
    lv_screen_load(splash.root());
    splash.play();
    lv_refr_now(nullptr);
    CHECK(splash.loops_done() == 0);
    for (int ms = 0; ms < hog::SplashScreen::loop_ms() + 50; ms += 10) {
      lv_tick_inc(10);
      lv_timer_handler();
    }
    CHECK(splash.loops_done() == 1);
    lv_screen_load(before);
  }
  lv_refr_now(nullptr);
}

TEST_CASE("ui: buzzer plays pause and resume, and ride end on save") {
  make_display();
  FakeBuzzer buzzer;
  hog::MemStorage st;
  hog::Recorder rec{st, test_clock};
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark, 0, hog::default_pages(), &rec, &buzzer};
  hog::Millis t = ride_for(app, engine, 10);
  CHECK(buzzer.sounds.empty());  // starting a ride is quiet
  app.handle({hog::Key::kStart, hog::Press::kShort}, t);  // pause
  t = ride_for(app, engine, 2, t);
  app.handle({hog::Key::kStart, hog::Press::kShort}, t);  // resume
  t = ride_for(app, engine, 2, t);
  CHECK(buzzer.sounds == std::vector<hog::Sound>{hog::Sound::kPause, hog::Sound::kResume});
  buzzer.sounds.clear();
  app.handle({hog::Key::kStart, hog::Press::kLong}, t);   // end prompt
  app.handle({hog::Key::kStart, hog::Press::kShort}, t);  // Save ride
  REQUIRE(app.mode() == hog::AppMode::kSummary);
  CHECK(buzzer.sounds == std::vector<hog::Sound>{hog::Sound::kRideEnd});
}

TEST_CASE("ui: buzzer plays ride end once on discard") {
  make_display();
  FakeBuzzer buzzer;
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark, 0, hog::default_pages(), nullptr, &buzzer};
  const hog::Millis t = ride_for(app, engine, 10);
  app.handle({hog::Key::kStart, hog::Press::kLong}, t);
  app.handle({hog::Key::kLap, hog::Press::kShort}, t);    // Discard
  app.handle({hog::Key::kStart, hog::Press::kShort}, t);
  app.handle({hog::Key::kStart, hog::Press::kShort}, t);  // confirm Discard
  REQUIRE(engine.snapshot().state == hog::RideTimer::State::kIdle);
  CHECK(std::count(buzzer.sounds.begin(), buzzer.sounds.end(), hog::Sound::kRideEnd) == 1);
}

TEST_CASE("ui: buzzer plays the route alert off course, never a turn sound for it") {
  make_display();
  FakeBuzzer buzzer;
  hog::RideEngine engine{hog::UserProfile{}};
  engine.set_route(nav_route());
  hog::App app{engine, hog::ThemeMode::kDark, 0, hog::default_pages(), nullptr, &buzzer};
  hog::Replay r = nav_replay();
  int alerts = 0;
  for (int s = 0; s <= 1100; ++s) {
    const std::size_t before = buzzer.sounds.size();
    nav_ride(app, engine, r, s, s);
    for (std::size_t i = before; i < buzzer.sounds.size(); ++i) {
      if (buzzer.sounds[i] == hog::Sound::kRouteAlert) {
        ++alerts;
        CHECK((engine.snapshot().off_course || engine.snapshot().wrong_way));
      }
    }
  }
  CHECK(alerts >= 1);
}

namespace {

// A phone that connects and sends PAIR when told to.
struct PhoneRadioStub : hog::PhoneRadio {
  std::vector<hog::PhoneRadioEvent> in;
  std::vector<std::vector<std::uint8_t>> sent;
  void pair(std::uint32_t code, std::uint8_t key_fill, const std::string& name) {
    hog::PhoneRadioEvent c;
    c.kind = hog::PhoneRadioEvent::Kind::kConnected;
    c.mtu = 247;
    in.push_back(c);
    hog::PhoneRadioEvent p;
    p.kind = hog::PhoneRadioEvent::Kind::kControl;
    p.data = {0x0A};
    for (int i = 0; i < 4; ++i) p.data.push_back(static_cast<std::uint8_t>(code >> (8 * i)));
    p.data.insert(p.data.end(), 16, key_fill);
    p.data.push_back(static_cast<std::uint8_t>(name.size()));
    p.data.insert(p.data.end(), name.begin(), name.end());
    in.push_back(p);
  }
  void set_advertising(Advertise) override {}
  void poll(std::vector<hog::PhoneRadioEvent>& out) override {
    for (auto& e : in) out.push_back(std::move(e));
    in.clear();
  }
  void notify(bool, std::span<const std::uint8_t> b) override { sent.emplace_back(b.begin(), b.end()); }
  std::size_t queued() const override { return 0; }
};

bool ok_config(std::string_view, std::string&) { return true; }

}  // namespace

TEST_CASE("ui: Settings > Phone pairs with a code, lists the phone and forgets it") {
  hog::MemStorage st;
  hog::RouteLibrary lib{st};
  hog::RideIndex idx{st};
  std::uint32_t next_code = 482913;
  hog::PhonePairing pairing{&st, [&] { return next_code; }};
  PhoneRadioStub radio;
  hog::PhoneLink link{radio, st, lib, idx, hog::ConfigChecks{ok_config, ok_config, ok_config}, &pairing};
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark};
  app.set_phone(&pairing, &link, [] { return std::string("ComputerHog 4F2A"); });
  app.show_home();
  app.open_settings();
  const int row = static_cast<int>(hog::SettingsItem::kPhone);
  CHECK(app.settings_screen()->label(row) == "Phone");
  CHECK(app.settings_screen()->value(row) == "Not paired");
  for (int i = 0; i < row; ++i) press(app, hog::Key::kLap);
  press(app, hog::Key::kStart);
  REQUIRE(app.mode() == hog::AppMode::kPhone);
  CHECK(app.choice_screen()->option_count() == 2);  // Pair, Close

  // Pair: the code is shown while pairing is open.
  press(app, hog::Key::kStart, hog::Press::kShort, 1000);
  REQUIRE(app.mode() == hog::AppMode::kPhonePair);
  CHECK(pairing.is_open());
  CHECK(app.choice_screen()->body() == "482 913");

  // Three wrong codes: a new one is shown.
  next_code = 7;
  for (int i = 0; i < 3; ++i) radio.pair(111111, 1, "iPhone");
  link.poll(2000);
  app.tick(2000);
  REQUIRE(app.mode() == hog::AppMode::kPhonePair);
  CHECK(app.choice_screen()->body() == "000 007");

  // The right one: "Paired", then the Phone page lists it as connected.
  radio.pair(7, 1, "iPhone");
  const hog::PhoneLink::Result r = link.poll(3000);
  REQUIRE(r.paired);
  app.phone_paired(*r.paired);
  CHECK(app.mode() == hog::AppMode::kPhonePaired);
  press(app, hog::Key::kStart, hog::Press::kShort, 3000);
  REQUIRE(app.mode() == hog::AppMode::kPhone);
  REQUIRE(app.choice_screen()->option_count() == 3);
  CHECK(app.choice_screen()->option_text(1) == "iPhone");
  CHECK(app.choice_screen()->option_detail(1) == "Connected");

  // Forget: Keep is first; Forget removes it.
  press(app, hog::Key::kLap);
  press(app, hog::Key::kStart);
  REQUIRE(app.mode() == hog::AppMode::kPhoneForget);
  CHECK(app.choice_screen()->selected() == 0);
  press(app, hog::Key::kLap);
  press(app, hog::Key::kStart);
  REQUIRE(app.mode() == hog::AppMode::kPhone);
  CHECK(pairing.phones().empty());
  CHECK(app.choice_screen()->option_count() == 2);

  // A code left alone runs out after 2 minutes: back to the Phone page.
  press(app, hog::Key::kStart, hog::Press::kShort, 10000);
  REQUIRE(app.mode() == hog::AppMode::kPhonePair);
  link.poll(10000 + hog::PhonePairing::kCodeMs);
  app.tick(10000 + hog::PhonePairing::kCodeMs);
  CHECK(app.mode() == hog::AppMode::kPhone);
  CHECK_FALSE(pairing.is_open());

  // Lap cancels the code; a long Lap leaves the Phone page for the settings.
  press(app, hog::Key::kStart, hog::Press::kShort, 200000);
  REQUIRE(pairing.is_open());
  press(app, hog::Key::kLap);
  CHECK(app.mode() == hog::AppMode::kPhone);
  CHECK_FALSE(pairing.is_open());
  press(app, hog::Key::kLap, hog::Press::kLong);
  CHECK(app.mode() == hog::AppMode::kSettings);
}

namespace {

// The relay as the unit sees it: a sign-in, the pinned collection and each route's TCX.
struct UiFakeRelay : hog::HttpClient {
  std::vector<hog::HttpRequest> seen;
  std::string pinned = R"({"collection":{"routes":[{"id":11,"name":"Cape Ann coastal","updated_at":"a"},)"
                       R"({"id":12,"name":"Charles River spin","updated_at":"a"}]}})";
  std::string tcx = [] {
    const auto b = navfix::read("nav_route_cues.tcx");
    return std::string(b.begin(), b.end());
  }();
  hog::HttpResponse send(const hog::HttpRequest& r) override {
    seen.push_back(r);
    if (r.url.ends_with("/rwgps/login")) {
      if (r.body.find("\"right-pw\"") == std::string::npos) {
        return {true, 401, R"({"error":"Ride with GPS did not accept that email and password."})", ""};
      }
      return {true, 200, R"({"token":"AT9","user_id":7,"user_name":"Jackson"})", ""};
    }
    if (r.url.ends_with("/rwgps/api/collections/pinned.json")) return {true, 200, pinned, ""};
    if (r.url.ends_with(".tcx")) return {true, 200, tcx, ""};
    return {true, 404, "{}", ""};
  }
};

void put_text(hog::MemStorage& st, const char* path, const std::string& s) {
  st.write_atomic(path, std::vector<std::uint8_t>(s.begin(), s.end()));
}

void save_wifi(hog::MemStorage& st) { put_text(st, "wifi.json", hog::write_wifi_json({{"Hog Barn", "oinkoink"}})); }

void save_rwgps(hog::MemStorage& st, bool auto_sync = true) {
  hog::RwgpsAccount a;
  a.relay = "https://relay.example.dev";
  a.token = "T1";
  a.user_name = "Jackson";
  a.auto_sync = auto_sync;
  put_text(st, hog::RwgpsSync::kAccountFile, hog::write_rwgps_account(a));
}

std::string file_text(hog::MemStorage& st, const char* path) {
  const auto b = st.read(path);
  return b ? std::string(b->begin(), b->end()) : std::string();
}

void run_now(std::function<void()> f) { f(); }

}  // namespace

TEST_CASE("ui: Routes syncs Ride with GPS when it opens, and new routes say New until opened") {
  make_display();
  hog::MemStorage st;
  save_wifi(st);
  save_rwgps(st);
  put_route(st, "routes/loop.gpx", "nav_route.gpx");
  hog::RouteLibrary lib{st};
  hog::FakeWifiRadio radio;
  hog::WifiManager wifi{radio, &st};
  UiFakeRelay relay;
  hog::RwgpsSync sync{relay, st, lib};
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark, 0, hog::default_pages(), nullptr, nullptr, &lib};
  app.set_wireless(&wifi, nullptr);
  app.set_route_sync(&sync, run_now);
  app.show_home();
  app.open_routes();
  REQUIRE(app.mode() == hog::AppMode::kRouteList);
  REQUIRE(app.route_list()->has_sync());
  CHECK(app.route_list()->sync_row().title == "Syncing...");
  CHECK(app.route_list()->sync_row().sub == "Joining Wi-Fi");
  CHECK(app.route_list()->selected() == 0);  // the routes stay usable meanwhile
  CHECK(radio.powered);
  lv_refr_now(nullptr);

  hog::Millis t = 0;
  for (int i = 0; i < 3 && app.route_list()->row_count() < 3; ++i) wireless_second(app, radio, nullptr, t);
  const hog::RouteListScreen* list = app.route_list();
  REQUIRE(list != nullptr);
  REQUIRE(list->row_count() == 3);
  CHECK(list->sync_row().title == "Synced: 2 new");
  int fresh = 0;
  for (int i = 0; i < list->row_count(); ++i) fresh += list->row(i).tag == "New" ? 1 : 0;
  CHECK(fresh == 2);
  CHECK(relay.seen.size() == 3);  // the list and two routes
  CHECK(relay.seen[0].headers[0].second == "Token T1");
  const auto acct = hog::parse_rwgps_account(file_text(st, hog::RwgpsSync::kAccountFile));
  REQUIRE(acct);
  lv_refr_now(nullptr);

  // Opening one's details takes its New away; Wi-Fi goes off on leaving.
  int row = 0;
  while (list->row(row).tag != "New") ++row;
  app.route_list();
  for (int i = 0; i < row; ++i) press(app, hog::Key::kLap);
  press(app, hog::Key::kStart);
  REQUIRE(app.mode() == hog::AppMode::kRouteDetail);
  press(app, hog::Key::kLap, hog::Press::kLong);
  REQUIRE(app.mode() == hog::AppMode::kRouteList);
  fresh = 0;
  for (int i = 0; i < app.route_list()->row_count(); ++i) fresh += app.route_list()->row(i).tag == "New" ? 1 : 0;
  CHECK(fresh == 1);
  press(app, hog::Key::kLap, hog::Press::kLong);
  CHECK(app.mode() == hog::AppMode::kHome);
  CHECK_FALSE(radio.powered);

  // Again: nothing changed on Ride with GPS.
  app.open_routes();
  for (int i = 0; i < 3 && app.route_list()->sync_row().title == "Syncing..."; ++i) wireless_second(app, radio, nullptr, t);
  CHECK(app.route_list()->sync_row().title == "Up to date");
  CHECK(app.route_list()->row_count() == 3);
}

TEST_CASE("ui: signing in to Ride with GPS on the unit keeps only the token, then syncs") {
  make_display();
  hog::MemStorage st;
  save_wifi(st);
  hog::RouteLibrary lib{st};
  hog::FakeWifiRadio radio;
  hog::WifiManager wifi{radio, &st};
  UiFakeRelay relay;
  hog::RwgpsSync sync{relay, st, lib};
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kLight, 0, hog::default_pages(), nullptr, nullptr, &lib};
  app.set_wireless(&wifi, nullptr);
  app.set_route_sync(&sync, run_now);
  app.show_home();
  app.open_routes();
  REQUIRE(app.mode() == hog::AppMode::kRouteList);
  CHECK(app.route_list()->selected() == hog::RouteListScreen::kSync);
  CHECK(app.route_list()->sync_row().sub == "Not signed in. Tap to set up");
  CHECK_FALSE(radio.powered);
  lv_refr_now(nullptr);

  press(app, hog::Key::kStart);  // not signed in: the Ride with GPS page
  REQUIRE(app.mode() == hog::AppMode::kRwgps);
  CHECK(app.choice_screen()->subtitle() == "Not signed in on this unit");
  CHECK(app.choice_screen()->option_text(0) == "Sign in from your phone");
  press(app, hog::Key::kStart);
  REQUIRE(app.mode() == hog::AppMode::kRwgpsPhone);
  lv_refr_now(nullptr);
  press(app, hog::Key::kStart);  // Back
  REQUIRE(app.mode() == hog::AppMode::kRwgps);
  press(app, hog::Key::kLap);
  press(app, hog::Key::kStart);  // Sign in here
  REQUIRE(app.mode() == hog::AppMode::kRwgpsKeyboard);
  CHECK(app.keyboard_screen()->text() == "https://");
  lv_refr_now(nullptr);
  app.keyboard_screen()->set_text("http://relay.example.dev");
  press(app, hog::Key::kStart);  // refused: asks again
  REQUIRE(app.mode() == hog::AppMode::kRwgpsKeyboard);
  app.keyboard_screen()->set_text("relay.example.dev/");
  press(app, hog::Key::kStart);
  app.keyboard_screen()->set_text("jackson@example.com");
  press(app, hog::Key::kStart);
  app.keyboard_screen()->set_text("wrong-pw");
  press(app, hog::Key::kStart);
  REQUIRE(app.mode() == hog::AppMode::kRwgps);
  CHECK(app.choice_screen()->subtitle() == "Joining Wi-Fi...");
  hog::Millis t = 0;
  for (int i = 0; i < 3 && app.choice_screen()->subtitle() == "Joining Wi-Fi..."; ++i) wireless_second(app, radio, nullptr, t);
  CHECK(app.choice_screen()->subtitle() == "Ride with GPS did not accept that email and password.");
  CHECK_FALSE(st.exists(hog::RwgpsSync::kAccountFile));

  // Again, with the right password; the relay address and email are kept.
  press(app, hog::Key::kLap);
  press(app, hog::Key::kStart);
  CHECK(app.keyboard_screen()->text() == "https://relay.example.dev");
  press(app, hog::Key::kStart);
  CHECK(app.keyboard_screen()->text() == "jackson@example.com");
  press(app, hog::Key::kStart);
  CHECK(app.keyboard_screen()->text().empty());
  app.keyboard_screen()->set_text("right-pw");
  press(app, hog::Key::kStart);
  for (int i = 0; i < 4 && app.mode() != hog::AppMode::kRouteList; ++i) wireless_second(app, radio, nullptr, t);
  REQUIRE(app.mode() == hog::AppMode::kRouteList);
  for (int i = 0; i < 2 && app.route_list()->row_count() < 2; ++i) wireless_second(app, radio, nullptr, t);
  CHECK(app.route_list()->row_count() == 2);
  CHECK(app.route_list()->sync_row().title == "Synced: 2 new");
  const std::string saved = file_text(st, hog::RwgpsSync::kAccountFile);
  CHECK(saved.find("AT9") != std::string::npos);
  CHECK(saved.find("right-pw") == std::string::npos);
  CHECK(saved.find("jackson@example.com") == std::string::npos);
  CHECK(relay.seen.back().headers[0].second == "Token AT9");

  // The page now offers Sync now, the automatic sync and Sign out.
  press(app, hog::Key::kLap, hog::Press::kLong);  // home
  app.open_routes();
  app.route_list();
  press(app, hog::Key::kLap, hog::Press::kLong);
  app.open_rwgps();
  REQUIRE(app.mode() == hog::AppMode::kRwgps);
  CHECK(app.choice_screen()->subtitle() == "Signed in as Jackson");
  CHECK(app.choice_screen()->option_text(2) == "Sign out");
  press(app, hog::Key::kLap);
  press(app, hog::Key::kStart);  // automatic sync off
  CHECK(app.choice_screen()->option_detail(1) == "Off");
  CHECK_FALSE(hog::parse_rwgps_account(file_text(st, hog::RwgpsSync::kAccountFile))->auto_sync);
  press(app, hog::Key::kLap);
  press(app, hog::Key::kStart);  // Sign out: the routes stay
  CHECK(app.choice_screen()->subtitle() == "Not signed in on this unit");
  CHECK_FALSE(st.exists(hog::RwgpsSync::kAccountFile));
  CHECK(lib.count() == 2);
}

TEST_CASE("ui: the sync row waits for the ride to end, and needs a saved network") {
  make_display();
  hog::MemStorage st;
  save_rwgps(st, false);
  put_route(st, "routes/loop.gpx", "nav_route.gpx");
  hog::RouteLibrary lib{st};
  hog::FakeWifiRadio radio;
  hog::WifiManager wifi{radio, &st};
  UiFakeRelay relay;
  hog::RwgpsSync sync{relay, st, lib};
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark, 0, hog::default_pages(), nullptr, nullptr, &lib};
  app.set_wireless(&wifi, nullptr);
  app.set_route_sync(&sync, run_now);
  app.show_home();
  app.open_routes();  // automatic sync is off: nothing starts
  REQUIRE(app.route_list()->selected() == hog::RouteListScreen::kSync);
  CHECK(app.route_list()->sync_row().title == "Sync Ride with GPS");
  CHECK(app.route_list()->sync_row().sub == "Not synced yet");
  press(app, hog::Key::kStart);
  CHECK(app.route_list()->sync_row().title == "Sync failed");
  CHECK(app.route_list()->sync_row().sub == "Set up Wi-Fi in Settings first");
  CHECK(relay.seen.empty());
  press(app, hog::Key::kStart, hog::Press::kLong);  // a long Start: the Ride with GPS page
  CHECK(app.mode() == hog::AppMode::kRwgps);
  press(app, hog::Key::kLap, hog::Press::kLong);
  REQUIRE(app.mode() == hog::AppMode::kRouteList);

  save_wifi(st);
  hog::WifiManager wifi2{radio, &st};
  app.set_wireless(&wifi2, nullptr);
  press(app, hog::Key::kLap, hog::Press::kLong);  // home
  press(app, hog::Key::kStart);  // Ride
  press(app, hog::Key::kStart);  // the ride starts
  REQUIRE(engine.snapshot().state == hog::RideTimer::State::kRunning);
  app.open_routes();
  press(app, hog::Key::kStart);
  CHECK(app.route_list()->sync_row().sub == "Sync after the ride");
  CHECK(relay.seen.empty());
  CHECK_FALSE(radio.powered);
}

TEST_CASE("ui: a route coming from the phone keeps the display lit until it is done") {
  make_display();
  hog::MemStorage st;
  hog::RouteLibrary lib{st};
  hog::RideIndex idx{st};
  PhoneRadioStub radio;
  hog::PhoneLink link{radio, st, lib, idx, hog::ConfigChecks{ok_config, ok_config, ok_config}, nullptr};
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark};
  FakeBacklight light;
  app.set_backlight(&light, 80);
  app.set_phone(nullptr, &link, [] { return std::string("ComputerHog 4F2A"); });
  app.show_home();
  app.tick(0);

  auto event = [&](hog::PhoneRadioEvent::Kind kind, std::vector<std::uint8_t> data) {
    hog::PhoneRadioEvent e;
    e.kind = kind;
    e.mtu = 247;
    e.data = std::move(data);
    radio.in.push_back(std::move(e));
  };
  using K = hog::PhoneRadioEvent::Kind;
  event(K::kConnected, {});
  // START: 100 bytes of GPX named "r", sent 10 bytes at a time, one frame every 20 s.
  std::vector<std::uint8_t> start{0x01, 100, 0, 0, 0, 0, 0, 0, 0, 1, 1, 'r'};
  event(K::kControl, start);
  link.poll(0);
  REQUIRE(link.busy());
  hog::Millis now = 0;
  for (std::uint16_t seq = 0; seq < 6; ++seq) {
    now += 20000;
    std::vector<std::uint8_t> frame{static_cast<std::uint8_t>(seq), static_cast<std::uint8_t>(seq >> 8)};
    frame.insert(frame.end(), 10, 'x');
    event(K::kData, frame);
    link.poll(now);
    lv_tick_inc(20000);
    app.tick(now);
    CHECK_FALSE(app.asleep());
  }
  REQUIRE(link.busy());

  // The phone goes away: the transfer ends, and a minute later the display sleeps as usual.
  event(K::kDisconnected, {});
  link.poll(now + 1000);
  CHECK_FALSE(link.busy());
  lv_tick_inc(59000);
  app.tick(now + 59000);
  CHECK_FALSE(app.asleep());
  lv_tick_inc(2000);
  app.tick(now + 61000);
  CHECK(app.asleep());
}

TEST_CASE("ui: the sync on opening Routes gives up quietly away from saved Wi-Fi") {
  make_display();
  hog::MemStorage st;
  save_wifi(st);
  save_rwgps(st);
  hog::RouteLibrary lib{st};
  hog::FakeWifiRadio radio;
  radio.in_range.clear();  // out riding, far from home
  hog::WifiManager wifi{radio, &st};
  UiFakeRelay relay;
  hog::RwgpsSync sync{relay, st, lib};
  hog::RideEngine engine{hog::UserProfile{}};
  hog::App app{engine, hog::ThemeMode::kDark, 0, hog::default_pages(), nullptr, nullptr, &lib};
  app.set_wireless(&wifi, nullptr);
  app.set_route_sync(&sync, run_now);
  app.show_home();
  app.open_routes();
  CHECK(app.route_list()->sync_row().title == "Syncing...");
  hog::Millis t = 0;
  for (int i = 0; i < 21; ++i) wireless_second(app, radio, nullptr, t);
  CHECK(app.route_list()->sync_row().title == "Sync Ride with GPS");
  CHECK(app.route_list()->sync_row().sub == "Not synced yet");
  CHECK(relay.seen.empty());
  // Asked for by hand, the same says why.
  press(app, hog::Key::kLap);  // round to the sync row (no routes)
  app.route_list();
  REQUIRE(app.route_list()->selected() == hog::RouteListScreen::kSync);
  press(app, hog::Key::kStart);
  for (int i = 0; i < 21; ++i) wireless_second(app, radio, nullptr, t);
  CHECK(app.route_list()->sync_row().title == "Sync failed");
  CHECK(app.route_list()->sync_row().sub == "No saved Wi-Fi network in range");
}
