#include "ui/app.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <utility>

#include "core/nav/climbs.hpp"
#include "core/nav/cues.hpp"
#include "core/nav/route_geometry.hpp"
#include "core/nav/route_summary.hpp"
#include "ui/route_pages.hpp"
#include "core/util/geo.hpp"

namespace hog {
namespace {

constexpr Millis kBannerMs = 3000;
constexpr Millis kStateAlertMs = 2000;

enum EndOption { kSaveOption, kDiscardOption, kResumeOption };
enum DiscardOption { kConfirmDiscard, kKeepRide };
enum ReceivedOption { kNavigate, kLater };
enum PowerOption { kTurnOffOption, kCancelOption };
enum ForgetOption { kForgetOption, kKeepOption };
constexpr const char* kHowToStartHint = "Tap, or Lap moves    hold Lap goes back";

// "strong signal" and so on, from the received signal strength in dBm.
const char* signal_word(int rssi) {
  if (rssi >= -65) return "strong signal";
  if (rssi >= -80) return "fair signal";
  return "weak signal";
}

// The sound for the prompter's beeps (core/nav/prompter.hpp): one beep is a turn coming up or
// the route's end, two are the turn itself or an off course / wrong way alert.
Sound nav_sound(int beeps, NavAlert alert) {
  switch (alert) {
    case NavAlert::kTurn: return beeps >= 2 ? Sound::kTurnNow : Sound::kTurnAhead;
    case NavAlert::kOffCourse:
    case NavAlert::kWrongWay: return Sound::kRouteAlert;
    case NavAlert::kFinished: return Sound::kRouteFinished;
    case NavAlert::kNone:
    case NavAlert::kLeadIn:
    case NavAlert::kBackOnCourse: break;
  }
  return beeps >= 2 ? Sound::kRouteAlert : Sound::kRouteFinished;
}

constexpr double kMetersPerMile = 1609.344;
constexpr double kFeetPerMeter = 3.2808399;

// "82.4 km, 1240 m", or just the distance when the route has no climbing.
std::string route_detail(double length_m, float ascent_m, Units u) {
  char buf[48];
  if (u == Units::kMetric) {
    std::snprintf(buf, sizeof buf, "%.1f km", length_m / 1000);
  } else {
    std::snprintf(buf, sizeof buf, "%.1f mi", length_m / kMetersPerMile);
  }
  std::string out = buf;
  if (ascent_m > 0) {
    if (u == Units::kMetric) {
      std::snprintf(buf, sizeof buf, ", %.0f m", ascent_m);
    } else {
      std::snprintf(buf, sizeof buf, ", %.0f ft", ascent_m * kFeetPerMeter);
    }
    out += buf;
  }
  return out;
}

}  // namespace

App::App(RideEngine& engine, ThemeMode initial, LocalTime local, std::vector<PageLayout> pages,
         Recorder* recorder, Buzzer* buzzer, RouteLibrary* routes)
    : engine_(engine),
      theme_(initial),
      local_(local),
      recorder_(recorder),
      buzzer_(buzzer),
      routes_(routes),
      screen_(pages, engine.profile().units, &local_) {
  screen_.set_nav_source(&engine_);
  screen_.set_on_pull_down([this] {
    open_ride_menu();
    refresh();
  });
  screen_.set_on_hold([this](int config_index) {
    // Holding a page opens the editor only between rides; mid-ride it is in the ride menu.
    if (mode_ != AppMode::kRide || ride_open()) return;
    open_page_editor(config_index < 0 ? 0 : config_index);
    refresh();
  });
  screen_.set_theme(theme_);
  // The pages given are taken as the rider's list, so the editor and holds can name them.
  for (const PageLayout& l : pages) configs_.push_back(to_config(l));
  if (configs_.empty()) configs_ = default_page_configs();
  screen_.set_pages(visible_layouts(configs_));
  lv_screen_load(screen_.root());
  refresh();
}

App::~App() {
  if (wake_catcher_ != nullptr) lv_obj_delete(wake_catcher_);  // on the top layer, not ours
}

void App::handle(ButtonEvent e, Millis now) {
  last_now_ = now;
  choice_input_at_ = now;
  last_input_ = now;
  cue_wake_until_.reset();  // a press keeps a display a cue woke lit
  touch_woke_ = false;
  if (asleep_) {
    // A press on a dark screen only wakes it, so a ride can't be paused, lapped or ended by
    // accident. A Power hold still goes on to ask about turning off.
    wake_display();
    if (e.key == Key::kPower && e.press == Press::kLong) open_power_confirm();  // never off at once
    refresh();
    return;
  }
  if (e.key == Key::kPower) {
    // Power is only ever power: a press puts the display to sleep, a hold asks to switch off
    // and a second hold confirms.
    if (e.press == Press::kLong) {
      if (mode_ == AppMode::kPowerConfirm) {
        turn_off(now);
      } else {
        open_power_confirm();
      }
    } else {
      sleep_display();
    }
    refresh();
    return;
  }
  switch (mode_) {
    case AppMode::kHome:
      handle_home(e, now);
      break;
    case AppMode::kSettings:
      handle_settings(e, now);
      break;
    case AppMode::kDateTime:
      handle_date_time(e, now);
      break;
    case AppMode::kSetTime:
      handle_set_time(e, now);
      break;
    case AppMode::kRide:
      handle_ride(e, now);
      break;
    case AppMode::kEndPrompt:
    case AppMode::kDiscardConfirm:
    case AppMode::kPowerConfirm:
    case AppMode::kRideMenu:
    case AppMode::kSensors:
    case AppMode::kSensorSearch:
    case AppMode::kSensorForget:
    case AppMode::kUsbDrive:
      handle_choice(e, now);
      break;
    case AppMode::kRouteList:
    case AppMode::kRouteDetail:
      handle_route_screens(e, now);
      break;
    case AppMode::kRouteStart:
    case AppMode::kRouteDelete:
    case AppMode::kRouteReceived:
    case AppMode::kTimeZone:
      handle_route_choice(e, now);
      break;
    case AppMode::kWifi:
    case AppMode::kWifiNetwork:
    case AppMode::kPassword:
    case AppMode::kUpdates:
      handle_wireless(e, now);
      break;
    case AppMode::kPageEdit:
      handle_page_edit(e, now);
      break;
    case AppMode::kPhone:
    case AppMode::kPhonePair:
    case AppMode::kPhonePaired:
    case AppMode::kPhoneForget:
      handle_phone(e, now);
      break;
    case AppMode::kRwgps:
    case AppMode::kRwgpsPhone:
    case AppMode::kRwgpsKeyboard:
      handle_rwgps(e, now);
      break;
    case AppMode::kZones:
      if (e.key == Key::kLap && e.press == Press::kLong) {
        close_zones();
      } else if (e.press == Press::kShort && e.key == Key::kLap) {
        zones_screen_->next();
      } else if (e.press == Press::kShort && e.key == Key::kStart) {
        zones_screen_->press();
      }
      break;
    case AppMode::kSummary:
      if (e.press != Press::kShort) break;
      if (e.key == Key::kLap) summary_->page_down();
      if (e.key == Key::kStart) after_ride();
      break;
  }
  watch_state(now);
  refresh();
}

void App::watch_state(Millis now) {
  using S = RideTimer::State;
  const S st = engine_.snapshot().state;
  const std::optional<S> before = seen_state_;
  seen_state_ = st;
  if (!before || *before == st || mode_ != AppMode::kRide) return;
  const bool was_paused = *before == S::kPaused || *before == S::kAutoPaused;
  std::optional<RideScreen::StateAlert> alert;
  if (*before == S::kRunning && st == S::kPaused) alert = RideScreen::StateAlert::kPaused;
  if (*before == S::kRunning && st == S::kAutoPaused) alert = RideScreen::StateAlert::kAutoPaused;
  if (was_paused && st == S::kRunning) alert = RideScreen::StateAlert::kResumed;
  if (!alert) return;
  play(*alert == RideScreen::StateAlert::kResumed ? Sound::kResume : Sound::kPause);
  screen_.show_state_alert(*alert);
  alert_until_ = now + kStateAlertMs;
}

void App::handle_ride(ButtonEvent e, Millis now) {
  using S = RideTimer::State;
  const S state = engine_.snapshot().state;
  switch (map_button(e, state)) {
    case Action::kStartPause:
      if (state == S::kIdle) {
        engine_.start(now);
      } else if (state == S::kRunning || state == S::kAutoPaused) {
        engine_.pause(now);
      } else if (state == S::kPaused) {
        engine_.resume(now);
      }
      break;
    case Action::kStopRide:
      // Pause while the rider decides, so the question does not add moving time.
      if (state == S::kRunning || state == S::kAutoPaused) engine_.pause(now);
      open_end_prompt();
      break;
    case Action::kNextPage:
      screen_.next_page();
      break;
    case Action::kPrevPage:
      screen_.prev_page();
      break;
    case Action::kLap: {
      engine_.lap(now);
      const RideSnapshot& s = engine_.snapshot();
      screen_.show_banner("LAP " + std::to_string(s.lap_number),
                          s.last_lap_ms ? format_duration(*s.last_lap_ms) : "");
      banner_until_ = now + kBannerMs;
      break;
    }
    case Action::kHome:
      if (home_enabled_) go_home();
      break;
    case Action::kPowerMenu:
      open_power_confirm();
      break;
    case Action::kNone:
      break;
  }
}

void App::handle_home(ButtonEvent e, Millis now) {
  if (e.press != Press::kShort) return;
  if (e.key == Key::kLap) home_->next();
  if (e.key == Key::kStart) choose_home(home_->selected(), now);
}

void App::choose_home(int option, Millis /*now*/) {
  if (option == HomeScreen::kSettings) {
    open_settings();
    return;
  }
  if (option == HomeScreen::kRoutes) {
    open_routes();
    return;
  }
  base_ = Base::kRide;
  show_base();
}

void App::handle_settings(ButtonEvent e, Millis now) {
  if (e.key == Key::kLap && e.press == Press::kLong) {
    go_home();
    return;
  }
  if (e.press != Press::kShort) return;
  if (e.key == Key::kLap) settings_->next();
  if (e.key == Key::kStart) choose_setting(settings_->selected(), now);
}

void App::choose_setting(int row, Millis /*now*/) {
  if (row == SettingsScreen::kBack) {
    go_home();
    return;
  }
  switch (static_cast<SettingsItem>(row)) {
    case SettingsItem::kBrightness:
      step_brightness();
      settings_->set_value(row, std::to_string(brightness_pct_) + "%");
      break;
    case SettingsItem::kTheme:
      toggle_theme();
      break;
    case SettingsItem::kDataScreens:
      open_page_editor(0);
      break;
    case SettingsItem::kZones:
      open_zones();
      break;
    case SettingsItem::kDateTime:
      open_date_time();
      break;
    case SettingsItem::kSensors:
      open_sensors();
      break;
    case SettingsItem::kWifi:
      open_wifi();
      break;
    case SettingsItem::kPhone:
      open_phone();
      break;
    case SettingsItem::kUpdates:
      open_updates();
      break;
    case SettingsItem::kUsbDrive:
      open_usb_drive();
      break;
    case SettingsItem::kTurnOff:
      open_power_confirm();
      break;
  }
}

void App::step_brightness() {
  // Steps up, and from the brightest back to the dimmest.
  int next = kBrightnessSteps[0];
  for (int step : kBrightnessSteps) {
    if (step > brightness_pct_) {
      next = step;
      break;
    }
  }
  brightness_pct_ = next;
  if (backlight_ != nullptr && !asleep_) backlight_->set_pct(brightness_pct_);
  settings_changed();
}

void App::toggle_theme() {
  set_theme(theme_ == ThemeMode::kDark ? ThemeMode::kLight : ThemeMode::kDark);
  settings_changed();
}

void App::settings_changed() {
  if (on_settings_changed_) on_settings_changed_(device_settings());
}

DeviceSettings App::device_settings() const {
  DeviceSettings d;
  d.dark_theme = theme_ == ThemeMode::kDark;
  d.brightness_pct = brightness_pct_;
  d.time_zone = local_.zone() != nullptr ? local_.zone()->id : "";
  d.clock_24h = local_.is_24h();
  d.time_auto = time_auto_;
  d.clock_adjust_s = clock_adjust_s_;
  if (zones_set_) {
    d.ftp_w = engine_.profile().ftp_w;
    d.max_hr = engine_.profile().max_hr;
  }
  return d;
}

void App::set_time_settings(const DeviceSettings& d) {
  local_.set_zone(find_time_zone(d.time_zone));
  local_.set_24h(d.clock_24h);
  time_auto_ = d.time_auto;
  clock_adjust_s_ = d.clock_adjust_s;
  engine_.set_gps_time(time_auto_);
  engine_.set_clock_adjust(clock_adjust_s_);
  if (d.ftp_w || d.max_hr) {
    engine_.set_zones(d.ftp_w.value_or(engine_.profile().ftp_w), d.max_hr.value_or(engine_.profile().max_hr));
  }
  refresh();
}

void App::open_date_time() {
  std::vector<SettingsRow> rows{
      {LV_SYMBOL_GPS, "Automatic time", ""},
      {LV_SYMBOL_EDIT, "Set by hand", ""},
      {LV_SYMBOL_HOME, "Time zone", ""},
      {LV_SYMBOL_REFRESH, "Clock", ""},
  };
  date_time_ = std::make_unique<SettingsScreen>("Date and time", std::move(rows), theme_, &local_);
  date_time_->set_on_tap([this](int row) {
    choose_date_time(row, last_now_);
    refresh();
  });
  base_ = Base::kDateTime;
  close_choice();
  refresh();
}

void App::refresh_date_time_values() {
  if (!date_time_) return;
  const RideSnapshot& s = engine_.snapshot();
  std::string auto_value = time_auto_ ? "GPS" : "Off";
  if (time_auto_ && !s.gps_utc_s) auto_value = "GPS, no fix yet";
  date_time_->set_value(static_cast<int>(DateTimeItem::kAuto), auto_value);
  date_time_->set_value(static_cast<int>(DateTimeItem::kSetTime),
                        s.utc_s ? local_.clock(*s.utc_s) : "Not set");
  date_time_->set_value(static_cast<int>(DateTimeItem::kZone), local_.zone_label());
  date_time_->set_value(static_cast<int>(DateTimeItem::kClock), local_.is_24h() ? "24-hour" : "12-hour");
}

void App::handle_date_time(ButtonEvent e, Millis now) {
  if (e.key == Key::kLap && e.press == Press::kLong) {
    back_to_settings();
    return;
  }
  if (e.press != Press::kShort) return;
  if (e.key == Key::kLap) date_time_->next();
  if (e.key == Key::kStart) choose_date_time(date_time_->selected(), now);
}

void App::choose_date_time(int row, Millis /*now*/) {
  if (row == SettingsScreen::kBack) {
    back_to_settings();
    return;
  }
  switch (static_cast<DateTimeItem>(row)) {
    case DateTimeItem::kAuto:
      time_auto_ = !time_auto_;
      engine_.set_gps_time(time_auto_);
      settings_changed();
      break;
    case DateTimeItem::kSetTime:
      open_set_time();
      break;
    case DateTimeItem::kZone:
      open_time_zones();
      break;
    case DateTimeItem::kClock:
      local_.set_24h(!local_.is_24h());
      settings_changed();
      break;
  }
  refresh_date_time_values();
}

void App::back_to_settings() {
  if (!settings_) {
    open_settings();
  } else {
    base_ = Base::kSettings;
    close_choice();
  }
  date_time_.reset();
}

void App::open_time_zones() {
  std::vector<ChoiceOption> options;
  int initial = 0;
  const auto zones = time_zones();
  const std::int64_t at = engine_.snapshot().utc_s.value_or(0);
  for (std::size_t i = 0; i < zones.size(); ++i) {
    LocalTime z;
    z.set_zone(&zones[i]);
    const int off = z.offset_min(at);
    char buf[24];
    if (off % 60 == 0) {
      std::snprintf(buf, sizeof buf, "UTC%+d", off / 60);
    } else {
      std::snprintf(buf, sizeof buf, "UTC%+d:%02d", off / 60, std::abs(off % 60));
    }
    options.push_back({zones[i].label, off == 0 ? "UTC" : buf});
    if (local_.zone() == &zones[i]) initial = static_cast<int>(i);
  }
  // With a fixed offset and no zone picked yet, start on a zone that matches it: one without summer
  // time first, then one whose standard (winter) offset matches, such as New York for -300.
  if (local_.zone() == nullptr) {
    const int fixed = local_.offset_min(at);
    int winter = -1;
    for (std::size_t i = 0; i < zones.size(); ++i) {
      if (zones[i].std_offset_min != fixed) continue;
      if (zones[i].dst == DstRule::kNone) {
        winter = static_cast<int>(i);
        break;
      }
      if (winter < 0) winter = static_cast<int>(i);
    }
    if (winter >= 0) initial = winter;
  }
  auto next = std::make_unique<ChoiceScreen>("Time zone", "Summer time is automatic", std::move(options),
                                             -1, theme_, "Tap, or Lap moves    hold Lap closes", initial);
  load_choice(std::move(next), AppMode::kTimeZone);
}

void App::open_set_time() {
  const RideSnapshot& s = engine_.snapshot();
  // Start from the time shown, or from the date this was written when there is none.
  const std::int64_t utc = s.utc_s.value_or(1'765'800'000);
  time_edit_ = std::make_unique<TimeEditScreen>(local_.to_local(utc), local_.is_24h(), theme_);
  time_edit_->set_on_done([this](bool save) {
    close_set_time(save);
    refresh();
  });
  lv_screen_load(time_edit_->root());
  mode_ = AppMode::kSetTime;
}

void App::handle_set_time(ButtonEvent e, Millis /*now*/) {
  if (e.key == Key::kLap && e.press == Press::kLong) {
    close_set_time(false);
    return;
  }
  if (e.press != Press::kShort) return;
  if (e.key == Key::kLap) time_edit_->next_row();
  if (e.key == Key::kStart) {
    if (time_edit_->selected() == TimeEditScreen::kSaveRow) {
      close_set_time(true);
    } else {
      time_edit_->step(time_edit_->selected(), 1);
    }
  }
}

void App::close_set_time(bool save) {
  if (save) {
    // The local time chosen, back to UTC with the offset that applies then.
    const std::int64_t local = time_edit_->local_seconds();
    std::int64_t utc = local - local_.offset_min(local) * 60LL;
    utc = local - local_.offset_min(utc) * 60LL;
    const RideSnapshot& s = engine_.snapshot();
    // Set by hand means GNSS time no longer replaces it; automatic time can be turned on again.
    time_auto_ = false;
    engine_.set_gps_time(false);
    if (s.unit_utc_s || s.gps_utc_s) {
      clock_adjust_s_ = utc - (s.unit_utc_s ? *s.unit_utc_s : *s.gps_utc_s);
    } else {
      engine_.set_clock(utc, last_now_);  // no clock at all yet: this becomes it
      clock_adjust_s_ = 0;
    }
    engine_.set_clock_adjust(clock_adjust_s_);
    engine_.tick(last_now_);  // the new time shows at once
    settings_changed();
  }
  base_ = Base::kDateTime;
  show_base();
  time_edit_.reset();
  refresh_date_time_values();
}

void App::learn_clock_adjust() {
  // With automatic time, once GNSS time is known the unit's clock is corrected by it, so the
  // next start shows the right time before the first fix. Saved only when it moves by more
  // than half a minute, so settings.json is not rewritten every second.
  if (!time_auto_) return;
  const RideSnapshot& s = engine_.snapshot();
  if (!s.gps_utc_s || !s.unit_utc_s) return;
  const std::int64_t want = *s.gps_utc_s - *s.unit_utc_s;
  if (std::llabs(want - clock_adjust_s_) <= 30 || std::llabs(want) > kMaxClockAdjustS) return;
  clock_adjust_s_ = want;
  engine_.set_clock_adjust(clock_adjust_s_);
  settings_changed();
}

void App::open_ride_menu() {
  if (mode_ != AppMode::kRide && mode_ != AppMode::kRideMenu) return;
  const int initial = choice_ && mode_ == AppMode::kRideMenu ? choice_->selected() : 0;
  base_ = Base::kRide;
  std::vector<ChoiceOption> options{
      {"Edit this screen", "Fields, layout and zone colours"},
      {"Routes", active_route_name_.empty() ? "None" : "Following " + active_route_name_},
      {"Sensors", sensors_value(false)},
      {"Brightness", std::to_string(brightness_pct_) + "%"},
      {"Theme", theme_ == ThemeMode::kDark ? "Dark" : "Light"},
      {"Close", ""},
  };
  // The ride keeps going underneath, recording as usual.
  auto next = std::make_unique<ChoiceScreen>(
      "Ride menu", "The ride keeps recording.", std::move(options), -1, theme_,
      ride_open() ? "Tap to choose    Start and Lap work the ride" : "Tap, or Lap moves    hold Lap closes",
      initial);
  load_choice(std::move(next), AppMode::kRideMenu);
}

void App::handle_choice(ButtonEvent e, Millis now) {
  const bool touch_menu = mode_ == AppMode::kRideMenu || sensor_mode();
  if (touch_menu && ride_open() && e.press == Press::kShort) {
    // Mid-ride the menu is for touch: a short Start or Lap closes it and pauses or laps as
    // usual, so a menu opened by accident never costs a lap or a pause.
    close_choice();
    handle_ride(e, now);
    return;
  }
  if (touch_menu && ride_open() && e.key == Key::kStart) {
    return;  // a long Start must not end the ride from under the menu
  }
  if (sensor_mode() && e.key == Key::kLap && e.press == Press::kLong) {
    // Back one step: from the search or "Forget?" to the sensor list, from there out.
    if (mode_ == AppMode::kSensors) {
      close_choice();
    } else {
      open_sensors();
    }
    return;
  }
  if ((mode_ == AppMode::kPowerConfirm || mode_ == AppMode::kRideMenu) && e.key == Key::kLap &&
      e.press == Press::kLong) {
    close_choice();
    return;
  }
  if (e.press != Press::kShort) return;
  if (mode_ == AppMode::kSensors) {
    if (e.key == Key::kLap) {
      sensors_screen_->next();
    } else {
      choose_sensor(sensors_screen_->selected());
    }
    return;
  }
  if (e.key == Key::kLap) {
    choice_->next();
    return;
  }
  choose(choice_->selected(), now);
}

void App::choose(int pick, Millis now) {
  switch (mode_) {
    case AppMode::kEndPrompt:
      if (pick == kSaveOption) save(now);
      if (pick == kDiscardOption) open_discard_confirm();
      if (pick == kResumeOption) {
        engine_.resume(now);
        back_to_ride();
      }
      break;
    case AppMode::kDiscardConfirm:
      if (pick == kConfirmDiscard) discard(now);
      if (pick == kKeepRide) open_end_prompt();
      break;
    case AppMode::kPowerConfirm:
      if (pick == kTurnOffOption) {
        turn_off(now);
      } else {
        close_choice();
      }
      break;
    case AppMode::kUsbDrive:
      // Done: the computer gives the storage back and the unit restarts.
      if (usb_leave_) usb_leave_();
      close_choice();
      break;
    case AppMode::kRouteReceived:
      if (pick == kNavigate) follow(received_path_);
      close_choice();
      break;
    case AppMode::kRideMenu:
      switch (static_cast<RideMenuItem>(pick)) {
        case RideMenuItem::kEditScreen:
          open_page_editor(screen_.page_config_index() < 0 ? 0 : screen_.page_config_index());
          break;
        case RideMenuItem::kRoutes:
          open_routes();
          break;
        case RideMenuItem::kSensors:
          open_sensors();
          break;
        case RideMenuItem::kBrightness:
          step_brightness();
          open_ride_menu();  // shows the new value
          break;
        case RideMenuItem::kTheme:
          toggle_theme();
          open_ride_menu();  // drawn again in the new theme
          break;
        case RideMenuItem::kClose:
          close_choice();
          break;
      }
      break;
    case AppMode::kSensors:
    case AppMode::kSensorSearch:
    case AppMode::kSensorForget:
      choose_sensor(pick);
      break;
    case AppMode::kTimeZone: {
      const auto zones = time_zones();
      if (pick >= 0 && pick < static_cast<int>(zones.size())) {
        local_.set_zone(&zones[static_cast<std::size_t>(pick)]);
        settings_changed();
      }
      close_choice();
      break;
    }
    case AppMode::kRouteStart:
      if (pick == 0) begin_route(StartWay::kToStart, now);
      if (pick == 1) begin_route(StartWay::kToNearest, now);
      if (pick == 2) begin_route(StartWay::kJustStart, now);
      if (pick < 0 || pick > 2) open_route_detail(list_index_);
      break;
    case AppMode::kRouteDelete:
      if (pick == 1) {
        delete_route();
      } else {
        open_route_detail(list_index_);
      }
      break;
    case AppMode::kWifi:
      choose_wifi(pick);
      break;
    case AppMode::kWifiNetwork:
      choose_wifi_network(pick);
      break;
    case AppMode::kUpdates:
      choose_update(pick);
      break;
    case AppMode::kPhone:
    case AppMode::kPhonePair:
    case AppMode::kPhonePaired:
    case AppMode::kPhoneForget:
      choose_phone(pick, now);
      break;
    case AppMode::kRwgps:
      choose_rwgps(pick, now);
      break;
    case AppMode::kRwgpsPhone:
      open_rwgps();
      break;
    default:
      break;
  }
}

void App::load_choice(std::unique_ptr<ChoiceScreen> next, AppMode mode) {
  if (sensors_ != nullptr && mode != AppMode::kSensorSearch) sensors_->stop_search();
  choice_input_at_ = last_now_;
  next->set_on_tap([this](int pick) {
    choice_input_at_ = last_now_;
    choose(pick, last_now_);
    refresh();
  });
  lv_screen_load(next->root());
  choice_ = std::move(next);
  sensors_screen_.reset();
  route_list_.reset();
  route_detail_.reset();
  mode_ = mode;
}

void App::show_base() {
  if (sensors_ != nullptr) sensors_->stop_search();
  switch (base_) {
    case Base::kRide:
      lv_screen_load(screen_.root());
      mode_ = AppMode::kRide;
      break;
    case Base::kHome:
      if (!home_) {
        home_ = std::make_unique<HomeScreen>(theme_, &local_);
        home_->set_on_tap([this](int option) {
          choose_home(option, last_now_);
          refresh();
        });
      }
      if (routes_ != nullptr) home_->set_routes_value(std::to_string(routes_->count()) + " saved");
      lv_screen_load(home_->root());
      mode_ = AppMode::kHome;
      break;
    case Base::kSettings:
      settings_->set_value(static_cast<int>(SettingsItem::kWifi), wifi_value());
      settings_->set_value(static_cast<int>(SettingsItem::kPhone), phone_value());
      settings_->set_value(static_cast<int>(SettingsItem::kSensors), sensors_value(true));
      settings_->set_value(static_cast<int>(SettingsItem::kDateTime), local_.zone_label());
      settings_->set_value(static_cast<int>(SettingsItem::kDataScreens), data_screens_value());
      settings_->set_value(static_cast<int>(SettingsItem::kZones), zones_value());
      lv_screen_load(settings_->root());
      mode_ = AppMode::kSettings;
      break;
    case Base::kSummary:
      lv_screen_load(summary_->root());
      mode_ = AppMode::kSummary;
      break;
    case Base::kDateTime:
      refresh_date_time_values();
      lv_screen_load(date_time_->root());
      mode_ = AppMode::kDateTime;
      break;
  }
  choice_.reset();
  sensors_screen_.reset();
  keyboard_.reset();
  page_editor_.reset();
  zones_screen_.reset();
  route_list_.reset();
  route_detail_.reset();
}

void App::close_choice() {
  show_base();
  if (pending_received_ && mode_ != AppMode::kSummary) {
    const std::string path = *pending_received_;
    pending_received_.reset();
    open_route_received(path);
  }
}

void App::show_home() {
  go_home();
  refresh();
}

void App::go_home() {
  home_enabled_ = true;
  base_ = Base::kHome;
  close_choice();
  // Deleted after home is on screen: LVGL must not be left without a screen.
  date_time_.reset();
  settings_.reset();
  summary_.reset();
  wireless_upkeep();
}

void App::open_settings() {
  std::vector<SettingsRow> rows{
      {LV_SYMBOL_EYE_OPEN, "Brightness", std::to_string(brightness_pct_) + "%"},
      {LV_SYMBOL_TINT, "Theme", theme_ == ThemeMode::kDark ? "Dark" : "Light"},
      {LV_SYMBOL_LIST, "Data screens", data_screens_value()},
      {LV_SYMBOL_CHARGE, "Zones", zones_value()},
      {LV_SYMBOL_BELL, "Date and time", local_.zone_label()},
      {LV_SYMBOL_BLUETOOTH, "Sensors", sensors_value(true)},
      {LV_SYMBOL_WIFI, "Wi-Fi", wifi_value()},
      {LV_SYMBOL_CALL, "Phone", phone_value()},
      {LV_SYMBOL_DOWNLOAD, "Updates", updater_ != nullptr ? updater_->running_version() : "Not available"},
      {LV_SYMBOL_USB, "USB drive", usb_enter_ ? "Copy maps" : "Not here"},
      {LV_SYMBOL_POWER, "Turn off", ""},
  };
  settings_ = std::make_unique<SettingsScreen>("Settings", std::move(rows), theme_, &local_);
  settings_->set_on_tap([this](int row) {
    choose_setting(row, last_now_);
    refresh();
  });
  base_ = Base::kSettings;
  close_choice();
  refresh();
}

void App::open_routes() {
  if (rwgps_ == nullptr) {
    open_route_list(0);
    return;
  }
  rwgps_account_ = rwgps_->account();
  if (!rwgps_->busy() && rwgps_waiting_ == RwgpsWork::kNone) rwgps_->clear_result();
  // Synced when the list opens, if the rider wants that and a network is saved to sync over.
  const bool auto_sync = rwgps_account_ && rwgps_account_->auto_sync && !ride_open() && wifi_ != nullptr &&
                         !wifi_->saved().empty() && !rwgps_->busy() && rwgps_waiting_ == RwgpsWork::kNone;
  if (auto_sync) {
    start_rwgps(RwgpsWork::kSync, last_now_);
    rwgps_auto_ = true;  // away from home Wi-Fi this fails every time: say nothing then
  }
  open_route_list(auto_sync || rwgps_->busy() ? 0 : RouteListScreen::kSync);
}

// Data screens and zones ----------------------------------------------------------------------

void App::set_page_configs(std::vector<PageConfig> configs) {
  configs_ = std::move(configs);
  if (configs_.empty()) configs_ = default_page_configs();
  screen_.set_pages(visible_layouts(configs_), screen_.page_config_index());
  refresh();
}

std::string App::data_screens_value() const {
  int shown = 0;
  for (const PageConfig& c : configs_) shown += c.visible ? 1 : 0;
  return std::to_string(shown) + " shown";
}

std::string App::zones_value() const {
  return "FTP " + std::to_string(static_cast<int>(std::lround(engine_.profile().ftp_w))) + " W";
}

void App::open_page_editor(int config_index) {
  if (sensors_ != nullptr) sensors_->stop_search();
  // From the ride menu or a held page the editor goes back to the ride; from the settings
  // there. Whatever list was up is closed under it.
  if (mode_ == AppMode::kRideMenu || mode_ == AppMode::kRide) base_ = Base::kRide;
  auto editor = std::make_unique<PageEditor>(configs_, config_index, theme_, engine_.profile().units, &local_,
                                             engine_.snapshot());
  editor->set_on_done([this] {
    close_page_editor();
    refresh();
  });
  page_editor_ = std::move(editor);  // its first screen is loaded already
  choice_.reset();
  sensors_screen_.reset();
  mode_ = AppMode::kPageEdit;
}

void App::close_page_editor() {
  if (!page_editor_) return;
  if (page_editor_->changed()) {
    configs_ = page_editor_->configs();
    const int keep = page_editor_->index();
    screen_.set_pages(visible_layouts(configs_), keep);
    if (on_pages_changed_) on_pages_changed_(configs_);
  }
  show_base();  // deletes the editor once the screen under it is loaded
}

void App::handle_page_edit(ButtonEvent e, Millis now) {
  if (ride_open() && e.press == Press::kShort) {
    // Mid-ride Start and Lap keep working the ride: the editor closes, keeping what was
    // changed, and the press pauses or laps as usual.
    close_page_editor();
    handle_ride(e, now);
    return;
  }
  if (ride_open() && e.key == Key::kStart) return;  // a long Start must not end the ride from here
  page_editor_->handle(e);
}

void App::open_zones() {
  const UserProfile& p = engine_.profile();
  zones_screen_ = std::make_unique<ZonesScreen>(p.ftp_w, p.max_hr, p, theme_);
  zones_screen_->set_on_back([this] {
    close_zones();
    refresh();
  });
  lv_screen_load(zones_screen_->root());
  mode_ = AppMode::kZones;
}

void App::close_zones() {
  if (!zones_screen_) return;
  const float ftp = static_cast<float>(zones_screen_->ftp_w());
  const int hr = zones_screen_->max_hr();
  const UserProfile& p = engine_.profile();
  if (std::lround(p.ftp_w) != std::lround(ftp) || p.max_hr != hr) {
    engine_.set_zones(ftp, hr);
    zones_set_ = true;
    settings_changed();
  }
  base_ = Base::kSettings;
  if (!settings_) {
    open_settings();
  } else {
    show_base();
  }
}

void App::set_backlight(Backlight* backlight, int brightness_pct) {
  backlight_ = backlight;
  brightness_pct_ = brightness_pct;
  if (backlight_ != nullptr && !asleep_) backlight_->set_pct(brightness_pct_);
}

namespace {

// A finger on the glass when the display goes dark must not go on to press what is under it.
void reset_touch() {
  for (lv_indev_t* i = lv_indev_get_next(nullptr); i != nullptr; i = lv_indev_get_next(i)) {
    if (lv_indev_get_type(i) == LV_INDEV_TYPE_POINTER) lv_indev_reset(i, nullptr);
  }
}

}  // namespace

void App::sleep_display() {
  if (asleep_) return;
  // "Turn off?" and the ride menu close first, so nothing is left waiting for an answer the
  // rider can't see.
  if (mode_ == AppMode::kPowerConfirm || mode_ == AppMode::kRideMenu) close_choice();
  asleep_ = true;
  if (backlight_ != nullptr) backlight_->set_pct(0);
  reset_touch();
  // Nothing on a dark screen can be pressed: every touch lands on this, and lifting the finger
  // wakes the display. Swipes stay on it too (no gesture bubbling), so no page turns.
  wake_catcher_ = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(wake_catcher_);
  lv_obj_set_size(wake_catcher_, LV_PCT(100), LV_PCT(100));
  lv_obj_set_clickable(wake_catcher_, true);
  lv_obj_set_gesture_bubble(wake_catcher_, false);
  lv_obj_set_scrollable(wake_catcher_, false);
  lv_obj_add_event_cb(wake_catcher_, &App::wake_on_touch, LV_EVENT_RELEASED, this);
  lv_obj_update_layout(wake_catcher_);  // sized now, so the very next touch finds it
}

void App::wake_on_touch(lv_event_t* e) {
  auto* self = static_cast<App*>(lv_event_get_user_data(e));
  if (!self->asleep_) return;
  self->cue_wake_until_.reset();  // the rider looked: like a press, the cue doesn't put it out
  self->wake_display();
  self->touch_woke_ = true;
  self->refresh();
}

void App::wake_display() {
  if (!asleep_) return;
  asleep_ = false;
  touch_woke_ = false;
  if (wake_catcher_ != nullptr) {
    lv_obj_delete_async(wake_catcher_);  // may be inside its own event
    lv_obj_set_hidden(wake_catcher_, true);
    lv_obj_set_clickable(wake_catcher_, false);
    wake_catcher_ = nullptr;
  }
  if (backlight_ != nullptr) backlight_->set_pct(brightness_pct_);
  lv_display_trigger_activity(nullptr);
}

void App::set_theme(ThemeMode mode) {
  theme_ = mode;
  screen_.set_theme(theme_);
  if (home_) home_->set_theme(theme_);
  if (settings_) {
    settings_->set_theme(theme_);
    settings_->set_value(static_cast<int>(SettingsItem::kTheme), theme_ == ThemeMode::kDark ? "Dark" : "Light");
  }
}

bool App::ride_open() const {
  // A stopped ride was already saved or discarded.
  using S = RideTimer::State;
  const S state = engine_.snapshot().state;
  return state == S::kRunning || state == S::kAutoPaused || state == S::kPaused;
}

void App::open_power_confirm() {
  // A question or list on screen is closed first; Cancel goes back to the screen under it.
  if (choice_) show_base();
  const bool riding = ride_open();
  auto next = std::make_unique<ChoiceScreen>(
      "Turn off?", riding ? "The ride is saved first." : "Hold Power again to turn off.",
      std::vector<ChoiceOption>{{riding ? "Save and turn off" : "Turn off", ""}, {"Cancel", ""}},
      kTurnOffOption, theme_, ChoiceScreen::kDefaultHint, kCancelOption);
  load_choice(std::move(next), AppMode::kPowerConfirm);
}

void App::open_usb_drive() {
  const int row = static_cast<int>(SettingsItem::kUsbDrive);
  if (!usb_enter_ || ride_open()) return;
  // The computer would take the eMMC away from a Ride with GPS sync still writing to it.
  if (rwgps_ != nullptr && rwgps_->busy()) {
    if (settings_) settings_->set_value(row, "Wait for the route sync");
    return;
  }
  if (!usb_enter_()) {
    if (settings_) settings_->set_value(row, "Failed");
    return;
  }
  auto next = std::make_unique<ChoiceScreen>(
      "USB drive", "Copy .map files into computerhog/maps, eject the drive, then choose Done.",
      std::vector<ChoiceOption>{{"Done", "Restarts the unit"}}, -1, theme_);
  load_choice(std::move(next), AppMode::kUsbDrive);
}

void App::turn_off(Millis now) {
  if (ride_open()) {
    const RideTimer::State state = engine_.snapshot().state;
    if (state == RideTimer::State::kRunning || state == RideTimer::State::kAutoPaused) {
      engine_.pause(now);
    }
    save(now);
    // If the file could not be written, stay on the summary saying so; the ride is closed
    // and recovered on the next start, and holding Power again switches off.
    if (recorder_ != nullptr && summary_ride_.empty()) return;
  } else {
    close_choice();
  }
  power_off_requested_ = true;
}

void App::after_ride() {
  engine_.reset();
  if (home_enabled_) {
    go_home();
  } else {
    back_to_ride();
  }
}

std::string App::ride_detail() const {
  std::string out = engine_.snapshot().gps_fix ? "GPS ready" : "Waiting for GPS";
  if (!active_route_name_.empty()) out += ", " + active_route_name_;
  return out;
}


void App::open_end_prompt() {
  const RideSnapshot& s = engine_.snapshot();
  const FormattedField dist = format_field(FieldId::kDistance, s, engine_.profile().units);
  auto next = std::make_unique<ChoiceScreen>(
      "End ride?", format_duration(s.moving_ms) + "  /  " + dist.value + " " + dist.unit,
      std::vector<std::string>{"Save ride", "Discard", "Resume"}, kDiscardOption, theme_);
  load_choice(std::move(next), AppMode::kEndPrompt);
}

void App::open_discard_confirm() {
  auto next = std::make_unique<ChoiceScreen>("Discard this ride?", "It cannot be recovered.",
                                             std::vector<std::string>{"Discard", "Keep"},
                                             kConfirmDiscard, theme_);
  load_choice(std::move(next), AppMode::kDiscardConfirm);
}

void App::save(Millis now) {
  engine_.stop(now);
  play(Sound::kRideEnd);
  std::string title = "Ride ended";
  summary_ride_.clear();
  if (recorder_ != nullptr) {
    const std::optional<std::string> path = recorder_->finish(engine_, now);
    title = path ? "Ride saved" : "Ride not saved";
    if (path) summary_ride_ = path->substr(path->rfind('/') + 1);
  }
  const RideSnapshot& s = engine_.snapshot();
  std::string subtitle;
  if (s.utc_s) subtitle = format_ride_start(*s.utc_s - s.elapsed_ms / 1000, local_);
  summary_ = std::make_unique<SummaryScreen>(title, subtitle, s, engine_.laps(),
                                             engine_.profile().units, theme_);
  // Only a saved ride can go to Strava; without a recorder there is nothing to say.
  if (recorder_ == nullptr) {
    summary_->set_note("");
  } else if (summary_ride_.empty()) {
    summary_->set_note(SummaryScreen::kNotSavedNote);
  }
  base_ = Base::kSummary;
  show_base();
}

void App::discard(Millis now) {
  engine_.stop(now);
  play(Sound::kRideEnd);
  if (recorder_ != nullptr) recorder_->discard();
  after_ride();
}

void App::play(Sound s) {
  if (buzzer_ != nullptr) buzzer_->play(s);
}

void App::back_to_ride() {
  base_ = Base::kRide;
  screen_.hide_banner();
  banner_until_.reset();
  screen_.hide_state_alert();
  alert_until_.reset();
  close_choice();
  summary_.reset();
}

// Routes ---------------------------------------------------------------------------------------

namespace {

// "3.2 km away" from `here` to `p`, or "Here" within the lead-in distance.
std::string away_text(LatLon here, LatLon p, Units u) {
  const double d = haversine_m(here, p);
  if (d <= kLeadInArriveM) return "Here";
  const FormattedField f = format_short_distance(d, u);
  return f.value + " " + f.unit + " away";
}

}  // namespace

void App::open_route_list(int initial) {
  if (routes_ == nullptr) return;
  const Units u = engine_.profile().units;
  const std::optional<LatLon> here = engine_.snapshot().rider_pos;
  list_entries_ = routes_->list();
  order_routes(list_entries_, here, active_route_path_);
  const std::size_t total = list_entries_.size();
  if (list_entries_.size() > kMaxPickerRoutes) list_entries_.resize(kMaxPickerRoutes);
  std::vector<RouteListRow> rows;
  const std::set<std::string> fresh = rwgps_ != nullptr ? rwgps_->fresh_paths() : std::set<std::string>{};
  for (const RouteEntry& e : list_entries_) {
    RouteListRow r;
    r.name = e.name;
    r.detail = e.readable ? route_detail(e.length_m, e.ascent_m, u) : "Can't read";
    r.outline = e.outline;
    if (!active_route_path_.empty() && e.path == active_route_path_ && engine_.navigator() != nullptr) {
      r.tag = "Following";
      r.tag_ok = true;
    } else if (fresh.count(e.path) > 0) {
      r.tag = "New";  // came down in a Ride with GPS sync, details not opened yet
      r.tag_ok = true;
    } else if (here && e.start) {
      r.tag = away_text(*here, *e.start, u);
    }
    rows.push_back(std::move(r));
  }
  std::string count;
  if (total > list_entries_.size()) {
    count = std::to_string(list_entries_.size()) + " of " + std::to_string(total);
  } else if (total > 0) {
    count = std::to_string(total) + " saved";
  }
  const std::string order = total == 0 ? "" : here ? "Nearest first" : "By name";
  std::optional<RouteSyncRow> sync;
  if (rwgps_ != nullptr) {
    if (!rwgps_account_) rwgps_account_ = rwgps_->account();
    sync = rwgps_row();
  }
  auto next = std::make_unique<RouteListScreen>(
      std::move(rows), count, order,
      rwgps_ != nullptr ? "No routes yet. Sync Ride with GPS or send one from your phone."
                        : "No routes yet. Send one from your phone.",
      theme_, &local_, initial, std::move(sync));
  next->set_on_tap([this](int row) {
    choice_input_at_ = last_now_;
    choose_route_list(row);
    refresh();
  });
  if (sensors_ != nullptr) sensors_->stop_search();
  choice_input_at_ = last_now_;
  lv_screen_load(next->root());
  route_list_ = std::move(next);
  route_detail_.reset();
  choice_.reset();
  sensors_screen_.reset();
  mode_ = AppMode::kRouteList;
}

void App::choose_route_list(int row) {
  if (row == RouteListScreen::kSyncHold) {
    open_rwgps();
    return;
  }
  if (row == RouteListScreen::kSync) {
    if (rwgps_ == nullptr) return;
    rwgps_account_ = rwgps_->account();
    if (!rwgps_account_) {
      open_rwgps();  // sign in first
    } else if (!rwgps_->busy() && rwgps_waiting_ == RwgpsWork::kNone) {
      start_rwgps(RwgpsWork::kSync, last_now_);
      if (route_list_) route_list_->set_sync(rwgps_row());
    }
    return;
  }
  if (row == RouteListScreen::kBack || row < 0 || row >= static_cast<int>(list_entries_.size())) {
    close_choice();
    return;
  }
  open_route_detail(row);
}

void App::open_route_detail(int index) {
  if (routes_ == nullptr || index < 0 || index >= static_cast<int>(list_entries_.size())) {
    open_route_list(0);
    return;
  }
  list_index_ = index;
  const RouteEntry& e = list_entries_[static_cast<std::size_t>(index)];
  if (rwgps_ != nullptr) rwgps_->mark_seen(e.path);  // no longer "New"
  const Units u = engine_.profile().units;
  const bool metric = u == Units::kMetric;
  RouteDetail d;
  d.name = e.name;
  const bool active = e.path == active_route_path_ && engine_.navigator() != nullptr;
  d.primary = active ? "Stop navigating" : "Navigate";
  if (std::optional<Course> c = routes_->load(e.path)) {
    ensure_cues(*c);
    d.line = route_outline(*c, 200);
    const double len = c->length_m();
    const FormattedField dist = format_short_distance(len, u);
    // Whole kilometres or miles from 10 up; format_short_distance gives metres under 1 km.
    char buf[24];
    std::snprintf(buf, sizeof buf, "%.1f", metric ? len / 1000 : len / 1609.344);
    d.stats[0] = {len >= 1000 ? buf : dist.value, len >= 1000 ? (metric ? "km" : "mi") : dist.unit};
    std::snprintf(buf, sizeof buf, "%.0f", metric ? c->total_ascent_m() : c->total_ascent_m() * 3.2808399);
    d.stats[1] = {buf, metric ? "m climb" : "ft climb"};
    int turns = 0;
    for (const Cue& q : c->cues) turns += is_turn(q.kind) && q.kind != CueKind::kStraight ? 1 : 0;
    d.stats[2] = {std::to_string(turns), turns == 1 ? "turn" : "turns"};
    if (c->has_elevation) {
      constexpr int kColumns = 112;  // 2 px each across the 224 px chart
      d.heights = sample_profile(*c, 0, len, kColumns);
      for (int i = 0; i < kColumns; ++i) {
        const double a = len * i / kColumns, b = len * (i + 1) / kColumns;
        const auto e0 = elevation_at(*c, a);
        const auto e1 = elevation_at(*c, b);
        const float grade = (e0 && e1 && b > a) ? static_cast<float>((*e1 - *e0) / (b - a) * 100) : 0.f;
        d.colors.push_back(grade_band_color(grade_band(grade)));
      }
    }
    // The rider is drawn with the route only when close enough not to shrink it to a dot.
    const std::optional<LatLon> here = engine_.snapshot().rider_pos;
    if (here && !d.line.empty()) {
      double extent = 0;
      for (const LatLon& p : d.line) extent = std::max(extent, haversine_m(d.line.front(), p));
      if (haversine_m(*here, d.line.front()) <= std::max(2000.0, extent)) d.you = here;
    }
  } else {
    d.stats = {{{"--", metric ? "km" : "mi"}, {"--", metric ? "m climb" : "ft climb"}, {"--", "turns"}}};
    d.no_profile = "This route can't be read";
  }
  auto next = std::make_unique<RouteDetailScreen>(std::move(d), theme_, &local_);
  next->set_on_tap([this](int button) {
    choice_input_at_ = last_now_;
    choose_route_detail(button, last_now_);
    refresh();
  });
  choice_input_at_ = last_now_;
  lv_screen_load(next->root());
  route_detail_ = std::move(next);
  route_list_.reset();
  choice_.reset();
  mode_ = AppMode::kRouteDetail;
}

void App::choose_route_detail(int button, Millis now) {
  if (button == RouteDetailScreen::kDelete) {
    open_route_delete();
    return;
  }
  if (button != RouteDetailScreen::kPrimary) {
    open_route_list(list_index_);
    return;
  }
  const RouteEntry& e = list_entries_[static_cast<std::size_t>(list_index_)];
  if (e.path == active_route_path_ && engine_.navigator() != nullptr) {
    stop_navigation();
    open_route_list(list_index_);
    return;
  }
  if (!e.readable) return;
  const std::optional<LatLon> here = engine_.snapshot().rider_pos;
  if (here) {
    if (std::optional<Course> c = routes_->load(e.path)) {
      const auto near = nearest_on_route(*c, *here);
      if (near && near->off_m > kAskHowToStartM) {
        open_route_start(near->off_m);
        return;
      }
    }
  }
  begin_route(StartWay::kJustStart, now);
}

void App::open_route_start(double off_m) {
  const RouteEntry& e = list_entries_[static_cast<std::size_t>(list_index_)];
  const Units u = engine_.profile().units;
  const std::optional<LatLon> here = engine_.snapshot().rider_pos;
  const FormattedField off = format_short_distance(off_m, u);
  std::string to_start = "Arrow to the first point";
  if (here && e.start) {
    const FormattedField f = format_short_distance(haversine_m(*here, *e.start), u);
    to_start = f.value + " " + f.unit + ", arrow to the first point";
  }
  std::vector<ChoiceOption> options{
      {"Go to start", to_start},
      {"Join nearest point", off.value + " " + off.unit + ", then on along the route"},
      {"Just start", "Off course until you reach it"},
  };
  auto next = std::make_unique<ChoiceScreen>("Start " + e.name, "You're " + off.value + " " + off.unit + " from this route.",
                                             std::move(options), -1, theme_, kHowToStartHint, 0);
  load_choice(std::move(next), AppMode::kRouteStart);
}

void App::begin_route(StartWay way, Millis now) {
  const RouteEntry& e = list_entries_[static_cast<std::size_t>(list_index_)];
  const std::optional<LatLon> here = engine_.snapshot().rider_pos;
  std::optional<LatLon> target;
  if (way == StartWay::kToStart) target = e.start;
  if (way == StartWay::kToNearest && here) {
    if (std::optional<Course> c = routes_->load(e.path)) {
      if (const auto near = nearest_on_route(*c, *here)) target = near->at;
    }
  }
  if (!follow(e.path)) return;
  lead_to_ = target;
  lead_to_start_ = way == StartWay::kToStart;
  // Choosing a route to ride starts the ride, unless one is already going.
  if (engine_.snapshot().state == RideTimer::State::kIdle) {
    engine_.start(now);
    touch_woke_ = false;  // a ride started by hand keeps the screen lit, as a button start does
  }
  back_to_ride();
  lead_in(now);
}

bool App::lead_in(Millis /*now*/) {
  if (!lead_to_) return false;
  const RideSnapshot& s = engine_.snapshot();
  if (engine_.navigator() == nullptr) {
    lead_to_.reset();
    return false;
  }
  NavPrompt p;
  p.alert = NavAlert::kLeadIn;
  p.note = lead_to_start_ ? "TO START" : "TO ROUTE";
  p.distance_m = -1;  // no fix yet: no distance
  if (s.rider_pos) {
    const double d = haversine_m(*s.rider_pos, *lead_to_);
    if (d <= kLeadInArriveM) {
      // There: follow the route from here, as if it had just been chosen.
      // The tracker may have locked onto the wrong part of the route on the way here.
      lead_to_.reset();
      follow(active_route_path_);
      prompter_.reset();
      return false;
    }
    p.distance_m = d;
    const double bearing = initial_bearing_deg(*s.rider_pos, *lead_to_);
    p.pointer_deg = static_cast<float>(std::fmod(bearing - s.heading_deg.value_or(0) + 360.0, 360.0));
  }
  screen_.show_nav(p, engine_.profile().units);
  return true;
}

void App::open_route_delete() {
  const RouteEntry& e = list_entries_[static_cast<std::size_t>(list_index_)];
  std::vector<ChoiceOption> options{{"Keep", ""}, {"Delete", "It can't be undone"}};
  auto next = std::make_unique<ChoiceScreen>("Delete route?", e.name, std::move(options), 1, theme_,
                                             ChoiceScreen::kDefaultHint, 0);
  load_choice(std::move(next), AppMode::kRouteDelete);
}

void App::delete_route() {
  const RouteEntry e = list_entries_[static_cast<std::size_t>(list_index_)];
  if (e.path == active_route_path_) stop_navigation();
  if (routes_ != nullptr) routes_->remove(e.path);
  if (rwgps_ != nullptr) rwgps_->forget_path(e.path);
  open_route_list(std::max(0, list_index_ - 1));
}

void App::handle_route_screens(ButtonEvent e, Millis now) {
  const bool list = mode_ == AppMode::kRouteList;
  if (e.press == Press::kLong) {
    if (list && e.key == Key::kStart && route_list_->selected() == RouteListScreen::kSync) {
      open_rwgps();
      return;
    }
    if (e.key != Key::kLap) return;
    if (list) {
      close_choice();
    } else {
      open_route_list(list_index_);
    }
    return;
  }
  if (e.key == Key::kLap) {
    if (list) {
      route_list_->next();
    } else {
      route_detail_->next();
    }
    return;
  }
  if (list) {
    if (route_list_->row_count() > 0 || route_list_->has_sync()) choose_route_list(route_list_->selected());
  } else {
    choose_route_detail(route_detail_->selected(), now);
  }
}

void App::route_received(const std::string& path) {
  if (mode_ != AppMode::kRide && mode_ != AppMode::kRouteList && mode_ != AppMode::kHome &&
      mode_ != AppMode::kSettings) {
    pending_received_ = path;
    return;
  }
  open_route_received(path);
}

void App::open_route_received(const std::string& path) {
  if (routes_ == nullptr) return;
  const auto course = routes_->load(path);
  if (!course) return;
  received_path_ = path;
  const std::string subtitle =
      course->name + ", " + route_detail(course->length_m(), course->total_ascent_m(), engine_.profile().units);
  const bool riding = engine_.snapshot().state != RideTimer::State::kIdle;
  auto next = std::make_unique<ChoiceScreen>(
      "Route received", subtitle, std::vector<ChoiceOption>{{"Navigate", ""}, {"Later", ""}}, -1, theme_,
      riding ? "Tap, or hold Start to navigate" : ChoiceScreen::kDefaultHint, kLater);
  load_choice(std::move(next), AppMode::kRouteReceived);
}

bool App::follow(const std::string& path) {
  auto course = routes_ != nullptr ? routes_->load(path) : std::nullopt;
  if (!course) return false;
  active_route_name_ = course->name;
  active_route_path_ = path;
  engine_.set_route(std::move(*course));
  prompter_.reset();
  return true;
}

void App::stop_navigation() {
  engine_.set_route(std::nullopt);
  active_route_name_.clear();
  active_route_path_.clear();
  prompter_.reset();
  lead_to_.reset();
}

void App::handle_route_choice(ButtonEvent e, Millis now) {
  const bool riding = engine_.snapshot().state != RideTimer::State::kIdle;
  if (mode_ == AppMode::kRouteReceived && riding) {
    // Mid-ride the question must not take over the ride buttons: a short Start or Lap closes
    // it as "Later" and pauses or laps as usual. A long Start navigates, a long Lap closes.
    if (e.press == Press::kShort) {
      close_choice();
      handle_ride(e, now);
      return;
    }
    if (e.key == Key::kStart) follow(received_path_);
    close_choice();
    return;
  }
  if (e.press == Press::kLong) {
    if (e.key != Key::kLap) return;
    if (mode_ == AppMode::kRouteStart || mode_ == AppMode::kRouteDelete) {
      open_route_detail(list_index_);
    } else {
      close_choice();
    }
    return;
  }
  if (e.key == Key::kLap) {
    choice_->next();
    return;
  }
  choose(choice_->selected(), now);
}

bool App::sensor_mode() const {
  return mode_ == AppMode::kSensors || mode_ == AppMode::kSensorSearch ||
         mode_ == AppMode::kSensorForget;
}

std::string App::sensors_value(bool short_form) const {
  if (sensors_ == nullptr || sensors_->paired_count() == 0) return "None paired";
  const std::size_t on = sensors_->connected_count();
  const std::size_t all = sensors_->paired_count();
  if (short_form) return std::to_string(on) + "/" + std::to_string(all) + " connected";
  return std::to_string(on) + " of " + std::to_string(all) + " connected";
}

void App::open_sensors(int initial) {
  if (sensors_ == nullptr) return;
  if (initial < 0 && mode_ == AppMode::kSensors && sensors_screen_) initial = sensors_screen_->selected();
  std::vector<SensorTile> tiles;
  for (const SensorStatus& st : sensors_->status()) {
    tiles.push_back({st.sensor.kind, st.sensor.name, st.state, st.battery_pct});
  }
  const int add = static_cast<int>(tiles.size());
  const bool can_add = sensors_->paired_count() < SensorManager::kMaxPaired;
  const std::string subtitle =
      sensors_->paired_count() == 0 ? "None paired yet." : sensors_value(false) + ".";
  auto next = std::make_unique<SensorsScreen>(std::move(tiles), can_add, subtitle, theme_,
                                              initial >= 0 ? initial : add);
  next->set_on_tap([this](int pick) {
    choice_input_at_ = last_now_;
    choose_sensor(pick);
    refresh();
  });
  sensors_seen_ = sensors_->revision();
  sensors_->stop_search();
  choice_input_at_ = last_now_;
  lv_screen_load(next->root());
  sensors_screen_ = std::move(next);  // the one it replaces is deleted once off screen
  choice_.reset();
  mode_ = AppMode::kSensors;
}

void App::open_sensor_search() {
  if (sensors_ == nullptr) return;
  // Keep the highlight on the same sensor (or Cancel) as the list grows.
  std::optional<BleAddress> keep;
  bool keep_cancel = mode_ != AppMode::kSensorSearch;
  if (mode_ == AppMode::kSensorSearch && choice_) {
    const int sel = choice_->selected();
    if (sel >= 0 && sel < static_cast<int>(search_shown_.size())) {
      keep = search_shown_[static_cast<std::size_t>(sel)];
    } else {
      keep_cancel = true;
    }
  }
  sensors_->start_search();
  search_shown_.clear();
  std::vector<ChoiceOption> options;
  int initial = -1;
  for (const FoundSensor& f : sensors_->found()) {
    if (keep && f.address == *keep) initial = static_cast<int>(options.size());
    search_shown_.push_back(f.address);
    options.push_back({f.name, std::string(sensor_kind_name(f.kind)) + ", " +
                                   (sensors_->can_pair(f.kind) ? signal_word(f.rssi) : "forget one first")});
  }
  options.push_back({"Cancel", ""});
  if (initial < 0 || keep_cancel) initial = static_cast<int>(options.size()) - 1;
  const std::string subtitle =
      search_shown_.empty() ? "Searching. Wake your sensor." : "Tap your sensor to pair it.";
  auto next = std::make_unique<ChoiceScreen>("Add sensor", subtitle, std::move(options), -1, theme_,
                                             "Tap, or Lap moves    hold Lap goes back", initial);
  sensors_seen_ = sensors_->revision();
  load_choice(std::move(next), AppMode::kSensorSearch);
}

void App::open_sensor_forget(int index) {
  const std::vector<SensorStatus> list = sensors_->status();
  if (index < 0 || index >= static_cast<int>(list.size())) return;
  forget_index_ = index;
  const PairedSensor& s = list[static_cast<std::size_t>(index)].sensor;
  auto next = std::make_unique<ChoiceScreen>(
      "Forget sensor?", s.name, std::vector<ChoiceOption>{{"Forget", ""}, {"Keep", ""}},
      kForgetOption, theme_, ChoiceScreen::kDefaultHint, kKeepOption);
  sensors_seen_ = sensors_->revision();
  load_choice(std::move(next), AppMode::kSensorForget);
}

void App::choose_sensor(int pick) {
  if (sensors_ == nullptr) return;
  if (mode_ == AppMode::kSensors) {
    const int paired = static_cast<int>(sensors_->paired_count());
    if (pick == SensorsScreen::kBack) {
      close_choice();
    } else if (pick < paired) {
      open_sensor_forget(pick);
    } else if (paired < static_cast<int>(SensorManager::kMaxPaired)) {
      open_sensor_search();  // the "+"; when full it does nothing
    }
    return;
  }
  if (mode_ == AppMode::kSensorSearch) {
    if (pick >= 0 && pick < static_cast<int>(search_shown_.size())) {
      // Two speed/cadence sensors are paired already: the list says so, the tap does nothing.
      if (!sensors_->pair(search_shown_[static_cast<std::size_t>(pick)])) return;
    }
    open_sensors();  // stops the search
    return;
  }
  if (mode_ == AppMode::kSensorForget) {
    const int index = forget_index_;
    forget_index_ = -1;
    if (pick == kForgetOption && index >= 0) {
      sensors_->forget(static_cast<std::size_t>(index));
      open_sensors();
    } else {
      open_sensors(index);  // back on the sensor kept
    }
  }
}

void App::follow_sensors() {
  if (sensors_ == nullptr || sensors_->revision() == sensors_seen_) return;
  sensors_seen_ = sensors_->revision();
  // Drawing the list again is not input: the idle time keeps running.
  const Millis input_at = choice_input_at_;
  if (mode_ == AppMode::kSensors) open_sensors();
  if (mode_ == AppMode::kSensorSearch) open_sensor_search();
  choice_input_at_ = input_at;
  if (mode_ == AppMode::kSettings) {
    settings_->set_value(static_cast<int>(SettingsItem::kSensors), sensors_value(true));
  }
}

void App::rides_synced(const std::vector<std::string>& names, Millis now) {
  const std::size_t n = names.size();
  if (n == 0) return;
  screen_.show_banner("SYNCED", std::to_string(n) + (n == 1 ? " ride" : " rides"));
  banner_until_ = now + kBannerMs;
  // Only the ride on the summary reaching Strava changes what the summary says.
  const bool this_ride = !summary_ride_.empty() &&
                         std::find(names.begin(), names.end(), summary_ride_) != names.end();
  if (summary_ && this_ride) summary_->set_note(SummaryScreen::kUploadedNote);
}

void App::pages_received(std::vector<PageConfig> configs, Millis now) {
  if (configs.empty()) return;
  if (page_editor_) {
    page_editor_->set_on_done({});
    if (mode_ == AppMode::kPageEdit) show_base();  // drops the edits: the phone's file wins
    page_editor_.reset();
  }
  set_page_configs(std::move(configs));
  screen_.show_banner("PAGES SAVED", "Now in use");
  banner_until_ = now + kBannerMs;
}

void App::config_received(const std::string& file, Millis now) {
  if (file == RwgpsSync::kAccountFile) {
    screen_.show_banner("RIDE WITH GPS", "Signed in");
    banner_until_ = now + kBannerMs;
    if (rwgps_ == nullptr) return;
    rwgps_account_ = rwgps_->account();
    rwgps_note_.clear();
    // Waiting for it on the sign-in pages: sync straight away and show the list.
    if (mode_ == AppMode::kRwgps || mode_ == AppMode::kRwgpsPhone) {
      if (!ride_open() && !rwgps_->busy() && rwgps_waiting_ == RwgpsWork::kNone) start_rwgps(RwgpsWork::kSync, now);
      open_route_list(0);
    }
    return;
  }
  screen_.show_banner(file == "pages.json" ? "PAGES SAVED" : "SETTINGS SAVED", "Restart to use");
  banner_until_ = now + kBannerMs;
}

void App::tick(Millis now) {
  last_now_ = now;
  if (recorder_ != nullptr && mode_ != AppMode::kSummary) recorder_->on_tick(engine_, now);
  if (banner_until_ && now >= *banner_until_) {
    screen_.hide_banner();
    banner_until_.reset();
  }
  watch_state(now);  // auto-pause and auto-resume happen in the engine's tick
  learn_clock_adjust();
  sleep_when_idle(now);
  if (alert_until_ && now >= *alert_until_) {
    screen_.hide_state_alert();
    alert_until_.reset();
  }
  if ((mode_ == AppMode::kRideMenu || mode_ == AppMode::kPowerConfirm) &&
      now - choice_input_at_ >= kIdleCloseMs) {
    close_choice();  // left open by a stray touch or press: back to what was there
  }
  if (sensor_mode() && ride_open() && now - choice_input_at_ >= kSensorIdleCloseMs) {
    close_choice();  // the ride's data must not stay covered
  }
  if (mode_ == AppMode::kPageEdit && ride_open() &&
      std::min<Millis>(now - choice_input_at_, lv_display_get_inactive_time(nullptr)) >= kSensorIdleCloseMs) {
    close_page_editor();  // the same for the editor, keeping what was changed
  }
  follow_sensors();
  // During a ride a route sent from a phone must not cover the data for long: after 10 s
  // the question closes as "Later" (the route stays in the list).
  if (mode_ == AppMode::kRouteReceived && engine_.snapshot().state != RideTimer::State::kIdle) {
    if (!received_since_) received_since_ = now;
    if (now - *received_since_ >= kReceivedTimeoutMs) close_choice();
  } else {
    received_since_.reset();
  }
  if (wifi_ != nullptr && wifi_->is_open()) wifi_->poll();
  if (mode_ == AppMode::kUpdates && pending_update_ != PendingUpdate::kNone && wifi_ != nullptr) {
    const WifiLink l = wifi_->link();
    const PendingUpdate what = pending_update_;
    if (l.state == WifiLinkState::kConnected) {
      pending_update_ = PendingUpdate::kNone;
      if (what == PendingUpdate::kCheck) updater_->check();
      if (what == PendingUpdate::kListen) updater_->listen(true);
    } else if (l.state != WifiLinkState::kConnecting && !wifi_->scanning()) {
      pending_update_ = PendingUpdate::kNone;  // no saved network joined: choose one
      open_wifi();
    }
  }
  if (mode_ == AppMode::kWifi || mode_ == AppMode::kUpdates) show_wireless_page(false);
  rwgps_upkeep(now);
  wireless_upkeep();
  phone_upkeep();
  // While leading the rider to the route the banner points there, and the route stays quiet.
  const int beeps = lead_in(now) ? 0 : prompter_.update(engine_.snapshot(), now);
  if (beeps > 0) play(nav_sound(beeps, prompter_.prompt().alert));
  // A turn or off-course cue lights a sleeping display for a while, then it goes dark again
  // unless the rider pressed something.
  if (beeps > 0 && asleep_) {
    wake_display();
    cue_wake_until_ = now + kCueWakeMs;
  }
  if (cue_wake_until_ && now >= *cue_wake_until_) {
    cue_wake_until_.reset();
    sleep_display();
  }
  if (!lead_to_) screen_.show_nav(prompter_.prompt(), engine_.profile().units);
  refresh();
}

void App::sleep_when_idle(Millis now) {
  if (!last_input_) last_input_ = now;
  using S = RideTimer::State;
  const S st = engine_.snapshot().state;
  const bool riding = st == S::kRunning || st == S::kAutoPaused || st == S::kPaused;
  // Only a display a tap woke during a ride is put out again: one woken on the home screen
  // stays as any lit screen does once a ride starts (a route's Navigate starts one by touch).
  if (!riding) touch_woke_ = false;
  // A route or ride going to or from the phone keeps the display lit until it is done.
  const bool transfer = phone_link_ != nullptr && phone_link_->busy();
  if (asleep_ || (riding && !touch_woke_) || transfer) {
    last_input_ = now;  // the minute starts again once the ride ends or the display wakes
    return;
  }
  // Buttons are timed here; touches by LVGL, which counts its own idle time.
  const Millis idle = std::min<Millis>(now - *last_input_, lv_display_get_inactive_time(nullptr));
  if (idle >= kSleepAfterMs) sleep_display();
}

void App::refresh() {
  screen_.set_route_loaded(engine_.navigator() != nullptr);
  const RideSnapshot& s = engine_.snapshot();
  const bool joined = wifi_ != nullptr && wifi_->is_open() && wifi_->link().state == WifiLinkState::kConnected;
  screen_.status_bar().set_wifi(joined);
  if (home_) home_->status_bar().set_wifi(joined);
  if (settings_) settings_->status_bar().set_wifi(joined);
  const bool phone = phone_link_ != nullptr && phone_link_->phone().has_value();
  screen_.status_bar().set_phone(phone);
  if (home_) home_->status_bar().set_phone(phone);
  if (settings_) settings_->status_bar().set_phone(phone);
  if (mode_ == AppMode::kRide) screen_.update(s);
  if (mode_ == AppMode::kHome) home_->update(s, ride_detail());
  if (mode_ == AppMode::kSettings) settings_->update(s);
  if (mode_ == AppMode::kRouteList && route_list_) {
    route_list_->update(s);
    if (route_list_->has_sync() && rwgps_ != nullptr) {
      const RouteSyncRow r = rwgps_row();
      const RouteSyncRow& was = route_list_->sync_row();
      if (r.title != was.title || r.sub != was.sub || r.progress_pct != was.progress_pct) route_list_->set_sync(r);
    }
  }
  if (mode_ == AppMode::kRouteDetail && route_detail_) route_detail_->update(s);
  if (mode_ == AppMode::kDateTime) {
    date_time_->update(s);
    refresh_date_time_values();
  }
  if (mode_ == AppMode::kPageEdit && page_editor_) page_editor_->update(s);
}


// Wi-Fi and updates ---------------------------------------------------------------------------

namespace {

std::string signal_words(int rssi) {
  if (rssi >= -60) return "strong signal";
  if (rssi >= -72) return "good signal";
  return "weak signal";
}

bool same_options(const std::vector<ChoiceOption>& a, const std::vector<ChoiceOption>& b) {
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); ++i) {
    if (a[i].text != b[i].text || a[i].detail != b[i].detail) return false;
  }
  return true;
}

constexpr std::size_t kMaxWifiRows = 10;
constexpr const char* kListHint = "Tap, or Lap moves    hold Lap closes";
enum UpdateRow { kGithubRow, kComputerRow, kCloseUpdatesRow };

}  // namespace

bool App::on_wireless_page() const {
  return mode_ == AppMode::kWifi || mode_ == AppMode::kWifiNetwork || mode_ == AppMode::kPassword ||
         mode_ == AppMode::kUpdates;
}

void App::wireless_upkeep() {
  // A ride wins over a download still running from Settings: stop it so Wi-Fi goes off.
  if (updater_ != nullptr && base_ == Base::kRide && updater_->status().stage == UpdateStage::kDownloading) {
    updater_->cancel();
  }
  const bool busy = (updater_ != nullptr && updater_->busy()) ||
                    (rwgps_ != nullptr && (rwgps_->busy() || rwgps_waiting_ != RwgpsWork::kNone));
  if (updater_ != nullptr && mode_ != AppMode::kUpdates &&
      updater_->status().stage == UpdateStage::kListening) {
    updater_->listen(false);
  }
  // Once on, Wi-Fi stays on in the settings (so a network joined on the Wi-Fi page is still
  // joined on Updates) and goes off on leaving them.
  const bool in_settings = on_wireless_page() || phone_mode() || mode_ == AppMode::kSettings || mode_ == AppMode::kDateTime ||
                           mode_ == AppMode::kTimeZone || mode_ == AppMode::kSetTime ||
                           (base_ != Base::kRide && (mode_ == AppMode::kSensors || mode_ == AppMode::kSensorSearch ||
                                                     mode_ == AppMode::kSensorForget));
  if (pending_update_ != PendingUpdate::kNone && mode_ != AppMode::kUpdates) pending_update_ = PendingUpdate::kNone;
  if (wifi_ != nullptr && wifi_->is_open() && !in_settings && !busy) {
    if (updater_ != nullptr) updater_->listen(false);  // nothing can reach it without Wi-Fi
    wifi_->close();
  }
}

std::string App::wifi_value() const {
  if (wifi_ == nullptr) return "Not available";
  const WifiLink l = wifi_->link();
  if (l.state == WifiLinkState::kConnected) return l.ssid;
  if (!wifi_->saved().empty()) return wifi_->saved().front().ssid;
  return "Not set up";
}

void App::open_wifi() {
  if (wifi_ == nullptr) return;
  if (settings_) base_ = Base::kSettings;
  wifi_->open();
  mode_ = AppMode::kWifi;
  show_wireless_page(true);
}

void App::open_updates() {
  if (updater_ == nullptr) return;
  if (settings_) base_ = Base::kSettings;
  // Joins a saved network on the way, for the check or the computer.
  if (wifi_ != nullptr) wifi_->open();
  mode_ = AppMode::kUpdates;
  show_wireless_page(true);
}

std::vector<ChoiceOption> App::wifi_options(std::string& subtitle) const {
  const WifiLink l = wifi_->link();
  const bool joined = l.state == WifiLinkState::kConnected;
  if (!wifi_->failed_ssid().empty()) {
    const std::string& name = wifi_->failed_ssid();
    switch (wifi_->failure()) {
      case WifiFailure::kWrongPassword: subtitle = "Wrong password for " + name; break;
      case WifiFailure::kNotFound: subtitle = name + " is out of range"; break;
      default: subtitle = "Couldn't join " + name; break;
    }
  } else if (joined) {
    subtitle = "Connected to " + l.ssid;
  } else if (l.state == WifiLinkState::kConnecting) {
    subtitle = "Joining " + l.ssid + "...";
  } else if (wifi_->scanning()) {
    subtitle = "Looking for networks...";
  } else if (wifi_->networks().empty()) {
    subtitle = "No networks found";
  } else {
    subtitle = "Tap a network to join it";
  }
  std::vector<ChoiceOption> options;
  for (const WifiAp& ap : wifi_->networks()) {
    if (options.size() == kMaxWifiRows) break;
    std::string detail;
    if (joined && ap.ssid == l.ssid) {
      detail = "Connected";
    } else if (l.state == WifiLinkState::kConnecting && ap.ssid == l.ssid) {
      detail = "Joining";
    } else if (wifi_->is_saved(ap.ssid)) {
      detail = "Saved";
    } else if (!ap.secured) {
      detail = "Open";
    }
    detail = detail.empty() ? signal_words(ap.rssi) : detail + ", " + signal_words(ap.rssi);
    detail[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(detail[0])));
    options.push_back({ap.ssid, detail});
  }
  options.push_back({wifi_->scanning() ? "Scanning..." : "Scan again", ""});
  options.push_back({"Close", ""});
  return options;
}

std::vector<ChoiceOption> App::update_options(std::string& subtitle) const {
  const UpdateStatus st = updater_->status();
  const WifiLink l = wifi_ != nullptr ? wifi_->link() : WifiLink{};
  subtitle = "Running " + updater_->running_version();
  if (l.state == WifiLinkState::kConnected) {
    subtitle += ", on " + l.ssid;
  } else if (l.state == WifiLinkState::kConnecting) {
    subtitle += ", joining Wi-Fi";
  } else {
    subtitle += ", no Wi-Fi";
  }
  const std::string pct = std::to_string(st.percent) + "%";
  ChoiceOption github{"Check for update", "Latest release on GitHub"};
  ChoiceOption computer{"Send from computer", "With tools/ota/push.py"};
  switch (st.stage) {
    case UpdateStage::kChecking: github = {"Checking...", "Latest release on GitHub"}; break;
    case UpdateStage::kUpToDate: github.detail = "Up to date"; break;
    case UpdateStage::kAvailable: github = {"Install " + st.version, "Newer release on GitHub"}; break;
    case UpdateStage::kDownloading: github = {"Downloading " + pct, st.version}; break;
    case UpdateStage::kListening: computer = {"Waiting for computer", "push.py --host " + st.address}; break;
    case UpdateStage::kReceiving: computer = {"Receiving " + pct, "From the computer"}; break;
    case UpdateStage::kInstalled: github = {"Restart now", st.version + " is installed"}; break;
    case UpdateStage::kFailed: github.detail = st.message; break;
    case UpdateStage::kIdle:
      if (!st.message.empty()) github.detail = st.message;
      break;
  }
  if (pending_update_ == PendingUpdate::kCheck) github.detail = "Joining Wi-Fi first...";
  if (pending_update_ == PendingUpdate::kListen) computer.detail = "Joining Wi-Fi first...";
  return {github, computer, {"Close", ""}};
}

void App::show_wireless_page(bool force) {
  const bool updates = mode_ == AppMode::kUpdates;
  std::string subtitle;
  std::vector<ChoiceOption> options = updates ? update_options(subtitle) : wifi_options(subtitle);
  if (!force && choice_ && subtitle == shown_subtitle_ && same_options(options, shown_options_)) return;
  int selected = 0;
  if (choice_ && !force) selected = std::min(choice_->selected(), static_cast<int>(options.size()) - 1);
  if (!updates) {
    wifi_rows_.clear();
    for (std::size_t i = 0; i + 2 < options.size(); ++i) wifi_rows_.push_back(options[i].text);
  }
  shown_subtitle_ = subtitle;
  shown_options_ = options;
  auto next = std::make_unique<ChoiceScreen>(updates ? "Updates" : "Wi-Fi", subtitle, std::move(options), -1,
                                             theme_, kListHint, selected);
  load_choice(std::move(next), updates ? AppMode::kUpdates : AppMode::kWifi);
  keyboard_.reset();  // after the new screen is up
}

void App::handle_wireless(ButtonEvent e, Millis now) {
  if (e.key == Key::kLap && e.press == Press::kLong) {
    if (mode_ == AppMode::kWifiNetwork || mode_ == AppMode::kPassword) {
      open_wifi();
    } else {
      close_choice();
      wireless_upkeep();
    }
    return;
  }
  if (e.press != Press::kShort) return;
  if (mode_ == AppMode::kPassword) {
    if (e.key == Key::kStart) close_password(true, keyboard_->text());
    return;
  }
  if (e.key == Key::kLap) {
    choice_->next();
    return;
  }
  choose(choice_->selected(), now);
}

void App::choose_wifi(int pick) {
  const int rows = static_cast<int>(wifi_rows_.size());
  if (pick < rows) {
    const std::string ssid = wifi_rows_[static_cast<std::size_t>(pick)];
    const WifiLink l = wifi_->link();
    if ((l.state == WifiLinkState::kConnected && l.ssid == ssid) || wifi_->is_saved(ssid)) {
      open_wifi_network(ssid);
      return;
    }
    const auto& nets = wifi_->networks();
    const auto ap = std::find_if(nets.begin(), nets.end(), [&](const WifiAp& a) { return a.ssid == ssid; });
    if (ap != nets.end() && !ap->secured) {
      wifi_->join(ssid, "");
      show_wireless_page(true);
    } else {
      open_password(ssid);
    }
    return;
  }
  if (pick == rows) {
    wifi_->rescan();
    show_wireless_page(false);
    return;
  }
  close_choice();
  wireless_upkeep();
}

void App::open_wifi_network(const std::string& ssid) {
  wifi_target_ = ssid;
  const WifiLink l = wifi_->link();
  const bool joined = l.state == WifiLinkState::kConnected && l.ssid == ssid;
  std::vector<ChoiceOption> options;
  if (!joined) options.push_back({"Join", ""});
  if (wifi_->is_saved(ssid)) options.push_back({"New password", ""});
  const int forget = static_cast<int>(options.size());
  options.push_back({"Forget", ""});
  options.push_back({"Close", ""});
  auto next = std::make_unique<ChoiceScreen>(ssid, joined ? "Connected, " + l.ip : "Saved network",
                                             std::move(options), forget, theme_, kListHint,
                                             static_cast<int>(joined ? 1 : 0));
  load_choice(std::move(next), AppMode::kWifiNetwork);
}

void App::choose_wifi_network(int pick) {
  const std::string what = choice_->option_text(pick);
  if (what == "Join") wifi_->join_saved(wifi_target_);
  if (what == "Forget") wifi_->forget(wifi_target_);
  if (what == "New password") {
    open_password(wifi_target_);
    return;
  }
  open_wifi();
}

void App::open_password(const std::string& ssid) {
  wifi_target_ = ssid;
  keyboard_ = std::make_unique<KeyboardScreen>(ssid, "", theme_);
  keyboard_->set_on_done([this](bool join, const std::string& password) {
    close_password(join, password);
    refresh();
  });
  lv_screen_load(keyboard_->root());
  choice_.reset();
  mode_ = AppMode::kPassword;
}

void App::close_password(bool join, const std::string& password) {
  if (join) wifi_->join(wifi_target_, password);
  open_wifi();
}

void App::type_password(const std::string& text) {
  if (!keyboard_) return;
  keyboard_->set_text(text);
  close_password(true, keyboard_->text());
}

void App::choose_update(int pick) {
  const UpdateStatus st = updater_->status();
  const bool online = wifi_ != nullptr && wifi_->link().state == WifiLinkState::kConnected;
  if (pick == kCloseUpdatesRow) {
    close_choice();
    wireless_upkeep();
    return;
  }
  if (updater_->busy()) return;  // the row shows the progress
  if (st.stage == UpdateStage::kInstalled) {
    updater_->restart();
    return;
  }
  // Opening Updates joins a saved network by itself, which takes a few seconds: a choice made
  // meanwhile waits for it. With no saved network in range, the Wi-Fi page opens instead.
  const WifiLink link = wifi_ != nullptr ? wifi_->link() : WifiLink{};
  const bool joining = wifi_ != nullptr && (link.state == WifiLinkState::kConnecting ||
                                            (wifi_->scanning() && !wifi_->saved().empty()));
  if (pick == kGithubRow) {
    if (st.stage == UpdateStage::kAvailable && online) {
      updater_->install();
    } else if (online) {
      updater_->check();
    } else if (joining) {
      pending_update_ = PendingUpdate::kCheck;
    } else {
      open_wifi();  // nothing to reach GitHub with yet
      return;
    }
  } else if (st.stage == UpdateStage::kListening) {
    updater_->listen(false);
  } else if (online) {
    updater_->listen(true);
  } else if (joining) {
    pending_update_ = PendingUpdate::kListen;
  } else {
    open_wifi();
    return;
  }
  show_wireless_page(false);
}

// Ride with GPS sync ---------------------------------------------------------------------------

namespace {

constexpr const char* kRwgpsHint = "Tap, or Lap moves    hold Lap goes back";
enum RwgpsRow { kRwgpsSyncRow, kRwgpsAutoRow, kRwgpsSignOutRow };
enum RwgpsSignInRow { kRwgpsPhoneRow, kRwgpsHereRow };

}  // namespace

std::string App::when_text(std::int64_t utc_s) const {
  const std::optional<std::int64_t> now = engine_.snapshot().utc_s;
  const std::int64_t day = local_.to_local(utc_s) / 86400;
  if (now) {
    const std::int64_t today = local_.to_local(*now) / 86400;
    if (day == today) return "today " + local_.clock(utc_s);
    if (day == today - 1) return "yesterday " + local_.clock(utc_s);
  }
  static const char* const kMonths[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                        "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  // Civil date from days since 1970 (Howard Hinnant's algorithm).
  const std::int64_t z = day + 719468;
  const std::int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const std::int64_t doe = z - era * 146097;
  const std::int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const std::int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const std::int64_t mp = (5 * doy + 2) / 153;
  const int d = static_cast<int>(doy - (153 * mp + 2) / 5 + 1);
  const int m = static_cast<int>(mp < 10 ? mp + 3 : mp - 9);
  return std::string(kMonths[m - 1]) + " " + std::to_string(d);
}

RouteSyncRow App::rwgps_row() const {
  RouteSyncRow r;
  r.title = "Sync Ride with GPS";
  const RwgpsStatus st = rwgps_->status();
  const bool waiting = rwgps_waiting_ != RwgpsWork::kNone;
  using Stage = RwgpsStatus::Stage;
  switch (st.stage) {
    case Stage::kSigningIn:
      r.title = "Signing in...";
      r.sub = waiting ? "Joining Wi-Fi" : "Checking with Ride with GPS";
      return r;
    case Stage::kSyncing:
      r.title = "Syncing...";
      r.progress_pct = st.total > 0 ? st.done * 100 / st.total : 0;
      if (waiting) {
        r.sub = "Joining Wi-Fi";
      } else if (st.total == 0) {
        r.sub = "Checking pinned routes";
      } else {
        r.sub = "Route " + std::to_string(std::min(st.done + 1, st.total)) + " of " + std::to_string(st.total);
        if (!st.current.empty()) r.sub += ", " + st.current;
      }
      return r;
    case Stage::kDone:
      if (!st.signed_in_now) {
        std::vector<std::string> parts;
        if (st.added > 0) parts.push_back(std::to_string(st.added) + " new");
        if (st.updated > 0) parts.push_back(std::to_string(st.updated) + " updated");
        if (st.failed > 0) parts.push_back(std::to_string(st.failed) + " failed");
        if (parts.empty()) {
          r.title = "Up to date";
        } else {
          r.title = "Synced: " + parts[0];
          for (std::size_t i = 1; i < parts.size(); ++i) r.title += ", " + parts[i];
        }
        if (rwgps_account_ && rwgps_account_->last_sync_utc) {
          std::string when = when_text(*rwgps_account_->last_sync_utc);
          when[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(when[0])));
          r.sub = when;
        }
        return r;
      }
      break;
    case Stage::kFailed:
      r.title = "Sync failed";
      r.sub = st.message;
      return r;
    case Stage::kIdle:
      break;
  }
  if (!rwgps_account_) {
    r.sub = "Not signed in. Tap to set up";
  } else if (ride_open()) {
    r.sub = "Sync after the ride";
  } else if (rwgps_account_->last_sync_utc) {
    r.sub = "Last synced " + when_text(*rwgps_account_->last_sync_utc);
  } else {
    r.sub = "Not synced yet";
  }
  return r;
}

void App::start_rwgps(RwgpsWork what, Millis now) {
  if (rwgps_ == nullptr || !run_background_) return;
  RwgpsStatus st;
  st.stage = RwgpsStatus::Stage::kFailed;
  if (ride_open()) {
    st.message = "Sync after the ride";
    rwgps_->show(st);
    return;
  }
  if (wifi_ == nullptr || wifi_->saved().empty()) {
    st.message = "Set up Wi-Fi in Settings first";
    rwgps_->show(st);
    return;
  }
  rwgps_->begin(what == RwgpsWork::kSync ? RwgpsStatus::Stage::kSyncing : RwgpsStatus::Stage::kSigningIn);
  rwgps_seen_ = rwgps_->status().stage;
  rwgps_waiting_ = what;
  rwgps_auto_ = false;  // the caller sets it for the sync on opening Routes
  rwgps_since_ = now;
  rwgps_cancel_ = false;
  if (!wifi_->is_open()) wifi_->open();
}

void App::rwgps_upkeep(Millis now) {
  if (rwgps_ == nullptr) return;
  // A ride wins: what is waiting is dropped, and a running sync stops after its current route.
  if (ride_open() && (rwgps_waiting_ != RwgpsWork::kNone || rwgps_->busy())) {
    rwgps_cancel_ = true;
    if (rwgps_waiting_ != RwgpsWork::kNone) {
      rwgps_waiting_ = RwgpsWork::kNone;
      rwgps_password_.clear();
      RwgpsStatus st;
      st.stage = RwgpsStatus::Stage::kFailed;
      st.message = "Stopped for the ride";
      rwgps_->show(st);
    }
  }
  if (rwgps_waiting_ != RwgpsWork::kNone && wifi_ != nullptr) {
    const WifiLink l = wifi_->link();
    const RwgpsWork what = rwgps_waiting_;
    if (l.state == WifiLinkState::kConnected) {
      rwgps_waiting_ = RwgpsWork::kNone;
      if (what == RwgpsWork::kSync) {
        run_background_([this] { rwgps_->sync(&rwgps_cancel_); });
      } else {
        const std::string relay = rwgps_relay_, email = rwgps_email_, password = rwgps_password_;
        rwgps_password_.clear();  // kept only until it is sent
        run_background_([this, relay, email, password] { rwgps_->login(relay, email, password); });
      }
    } else if (now - rwgps_since_ >= kSyncJoinMs) {
      rwgps_waiting_ = RwgpsWork::kNone;
      rwgps_password_.clear();
      if (rwgps_auto_) {
        rwgps_->show(RwgpsStatus{});  // the row goes back to "Last synced ..."
        rwgps_seen_ = RwgpsStatus::Stage::kIdle;
      } else {
        RwgpsStatus st;
        st.stage = RwgpsStatus::Stage::kFailed;
        st.message = "No saved Wi-Fi network in range";
        rwgps_->show(st);
      }
    }
  }
  const RwgpsStatus st = rwgps_->status();
  if (st.stage == rwgps_seen_) return;
  const RwgpsStatus::Stage was = rwgps_seen_;
  rwgps_seen_ = st.stage;
  if (st.stage == RwgpsStatus::Stage::kDone && st.signed_in_now) {
    // Signed in: sync at once over the network just joined, and show it on the list.
    rwgps_account_ = rwgps_->account();
    rwgps_note_.clear();
    start_rwgps(RwgpsWork::kSync, now);
    if (mode_ == AppMode::kRwgps || mode_ == AppMode::kRouteList) open_route_list(0);
    return;
  }
  if (st.stage == RwgpsStatus::Stage::kDone && was == RwgpsStatus::Stage::kSyncing) {
    if (std::optional<RwgpsAccount> a = rwgps_->account()) {
      if (const std::optional<std::int64_t> t = engine_.snapshot().utc_s) a->last_sync_utc = *t;
      rwgps_->save_account(*a);
      rwgps_account_ = a;
    }
    // New routes go into the list, keeping the highlight where it was.
    if (mode_ == AppMode::kRouteList && route_list_) open_route_list(route_list_->selected());
    return;
  }
  if (st.stage == RwgpsStatus::Stage::kFailed && was == RwgpsStatus::Stage::kSigningIn) {
    rwgps_note_ = st.message;
    rwgps_->clear_result();
    rwgps_seen_ = RwgpsStatus::Stage::kIdle;
    if (mode_ == AppMode::kRwgps) open_rwgps();
    return;
  }
  if (mode_ == AppMode::kRwgps) open_rwgps();
}

void App::open_rwgps() {
  if (rwgps_ == nullptr) return;
  rwgps_account_ = rwgps_->account();
  const int selected = mode_ == AppMode::kRwgps && choice_ ? choice_->selected() : 0;
  std::string subtitle;
  std::vector<ChoiceOption> options;
  int alert = -1;
  const RwgpsStatus st = rwgps_->status();
  if (rwgps_account_) {
    subtitle = rwgps_account_->user_name.empty() ? "Signed in" : "Signed in as " + rwgps_account_->user_name;
    std::string sync_detail = "Your pinned routes";
    if (rwgps_->busy()) {
      sync_detail = "Syncing now";
    } else if (rwgps_account_->last_sync_utc) {
      sync_detail = "Last synced " + when_text(*rwgps_account_->last_sync_utc);
    }
    options.push_back({"Sync now", sync_detail});
    options.push_back({"Sync when Routes opens",
                       rwgps_account_->auto_sync ? "On (needs a saved Wi-Fi network)" : "Off"});
    options.push_back({"Sign out", "Routes already synced stay"});
    alert = kRwgpsSignOutRow;
  } else {
    if (st.stage == RwgpsStatus::Stage::kSigningIn) {
      subtitle = rwgps_waiting_ != RwgpsWork::kNone ? "Joining Wi-Fi..." : "Signing in...";
    } else if (!rwgps_note_.empty()) {
      subtitle = rwgps_note_;
    } else {
      subtitle = "Not signed in on this unit";
    }
    options.push_back({"Sign in from your phone", "Phone page, Routes, Send sign-in"});
    options.push_back({"Sign in here", "Type your Ride with GPS email and password once"});
  }
  auto next = std::make_unique<ChoiceScreen>("Ride with GPS", subtitle, std::move(options), alert, theme_,
                                             kRwgpsHint, selected);
  load_choice(std::move(next), AppMode::kRwgps);
  keyboard_.reset();  // after the new screen is up
}

void App::choose_rwgps(int pick, Millis now) {
  if (rwgps_ == nullptr) return;
  if (!rwgps_account_) {
    if (rwgps_->busy() || rwgps_waiting_ != RwgpsWork::kNone) return;  // signing in
    if (pick == kRwgpsPhoneRow) open_rwgps_phone();
    if (pick == kRwgpsHereRow) {
      rwgps_note_.clear();
      open_rwgps_keyboard(0);
    }
    return;
  }
  if (pick == kRwgpsSyncRow) {
    if (!rwgps_->busy() && rwgps_waiting_ == RwgpsWork::kNone) start_rwgps(RwgpsWork::kSync, now);
    open_route_list(0);
  } else if (pick == kRwgpsAutoRow) {
    RwgpsAccount a = *rwgps_account_;
    a.auto_sync = !a.auto_sync;
    rwgps_->save_account(a);
    open_rwgps();
  } else if (pick == kRwgpsSignOutRow) {
    // A sync running in the background finishes first; one still waiting for Wi-Fi is dropped.
    if (rwgps_->busy() && rwgps_waiting_ == RwgpsWork::kNone) return;
    rwgps_waiting_ = RwgpsWork::kNone;
    rwgps_->sign_out();
    rwgps_->show(RwgpsStatus{});
    rwgps_seen_ = RwgpsStatus::Stage::kIdle;
    open_rwgps();
  }
}

void App::open_rwgps_phone() {
  auto next = std::make_unique<ChoiceScreen>("Sign in from phone", "", std::vector<ChoiceOption>{{"Back", ""}}, -1,
                                             theme_, "Start goes back", 0);
  next->set_body("", "On your phone open the ComputerHog page and connect to this unit. In Routes, sign in to "
                     "Ride with GPS and tap Send sign-in. It syncs as soon as the sign-in arrives.");
  load_choice(std::move(next), AppMode::kRwgpsPhone);
}

void App::open_rwgps_keyboard(int step, const std::string& problem) {
  rwgps_step_ = step;
  std::string initial, label, hint = "Tick or Start goes on    hold Lap goes back";
  bool secret = false;
  int max_len = 100;
  if (step == 0) {
    if (rwgps_relay_.empty()) rwgps_relay_ = rwgps_account_ ? rwgps_account_->relay : "https://";
    initial = rwgps_relay_;
    label = problem.empty() ? "Your relay address" : problem;
    max_len = 120;
  } else if (step == 1) {
    initial = rwgps_email_;
    label = "Ride with GPS email";
  } else {
    label = "Ride with GPS password";
    hint = "Tick or Start signs in    hold Lap goes back";
    secret = true;
  }
  auto next = std::make_unique<KeyboardScreen>("Ride with GPS", initial, theme_);
  next->set_field(label, hint, secret, max_len);
  next->set_on_done([this](bool ok, const std::string& text) {
    close_rwgps_keyboard(ok, text, last_now_);
    refresh();
  });
  lv_screen_load(next->root());
  keyboard_ = std::move(next);
  choice_.reset();
  route_list_.reset();
  mode_ = AppMode::kRwgpsKeyboard;
}

void App::close_rwgps_keyboard(bool ok, const std::string& text, Millis now) {
  if (!ok) {
    if (rwgps_step_ == 0) {
      open_rwgps();
    } else {
      open_rwgps_keyboard(rwgps_step_ - 1);
    }
    return;
  }
  if (rwgps_step_ == 0) {
    const std::string relay = normalize_relay(text);
    if (relay.empty()) {
      rwgps_relay_ = text;
      open_rwgps_keyboard(0, "That is not an https address");
      return;
    }
    rwgps_relay_ = relay;
    open_rwgps_keyboard(1);
  } else if (rwgps_step_ == 1) {
    rwgps_email_ = text;
    open_rwgps_keyboard(2);
  } else {
    rwgps_password_ = text;
    rwgps_note_.clear();
    start_rwgps(RwgpsWork::kLogin, now);
    if (rwgps_->status().stage == RwgpsStatus::Stage::kFailed) {
      rwgps_password_.clear();
      rwgps_note_ = rwgps_->status().message;
      rwgps_->clear_result();
      rwgps_seen_ = RwgpsStatus::Stage::kIdle;
    }
    open_rwgps();
  }
}

void App::handle_rwgps(ButtonEvent e, Millis now) {
  if (e.key == Key::kLap && e.press == Press::kLong) {
    if (mode_ == AppMode::kRwgpsKeyboard) {
      close_rwgps_keyboard(false, "", now);
    } else if (mode_ == AppMode::kRwgpsPhone) {
      open_rwgps();
    } else {
      open_route_list(RouteListScreen::kSync);
    }
    return;
  }
  if (e.press != Press::kShort) return;
  if (mode_ == AppMode::kRwgpsKeyboard) {
    if (e.key == Key::kStart) close_rwgps_keyboard(true, keyboard_->text(), now);
    return;
  }
  if (e.key == Key::kLap) {
    choice_->next();
    return;
  }
  choose(choice_->selected(), now);
}

}  // namespace hog
