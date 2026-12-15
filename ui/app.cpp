#include "ui/app.hpp"

#include <algorithm>
#include <cstdio>
#include <utility>

namespace hog {
namespace {

constexpr Millis kBannerMs = 3000;
constexpr Millis kStateAlertMs = 2000;

enum EndOption { kSaveOption, kDiscardOption, kResumeOption };
enum DiscardOption { kConfirmDiscard, kKeepRide };
enum ReceivedOption { kNavigate, kLater };
enum PowerOption { kTurnOffOption, kCancelOption };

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

App::App(RideEngine& engine, ThemeMode initial, int utc_offset_min, std::vector<PageLayout> pages,
         Recorder* recorder, Buzzer* buzzer, RouteLibrary* routes)
    : engine_(engine),
      theme_(initial),
      utc_offset_min_(utc_offset_min),
      recorder_(recorder),
      buzzer_(buzzer),
      routes_(routes),
      screen_(std::move(pages), engine.profile().units, utc_offset_min) {
  screen_.set_nav_source(&engine_);
  screen_.set_on_pull_down([this] {
    open_ride_menu();
    refresh();
  });
  screen_.set_theme(theme_);
  lv_screen_load(screen_.root());
  refresh();
}

void App::handle(ButtonEvent e, Millis now) {
  last_now_ = now;
  choice_input_at_ = now;
  if (e.key == Key::kPower) {
    // Power is only ever power: a hold asks to switch off, a second hold confirms.
    if (e.press == Press::kLong) {
      if (mode_ == AppMode::kPowerConfirm) {
        turn_off(now);
      } else {
        open_power_confirm();
      }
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
    case AppMode::kRide:
      handle_ride(e, now);
      break;
    case AppMode::kEndPrompt:
    case AppMode::kDiscardConfirm:
    case AppMode::kPowerConfirm:
    case AppMode::kRideMenu:
    case AppMode::kUsbDrive:
      handle_choice(e, now);
      break;
    case AppMode::kRoutePicker:
    case AppMode::kRouteReceived:
      handle_route_choice(e, now);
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
    case SettingsItem::kRoutes:
      open_route_picker();
      break;
    case SettingsItem::kSensors:
      break;  // nothing to pair yet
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
  if (backlight_ != nullptr) backlight_->set_pct(brightness_pct_);
  if (on_display_changed_) on_display_changed_(theme_, brightness_pct_);
}

void App::toggle_theme() {
  set_theme(theme_ == ThemeMode::kDark ? ThemeMode::kLight : ThemeMode::kDark);
  if (on_display_changed_) on_display_changed_(theme_, brightness_pct_);
}

void App::open_ride_menu() {
  if (mode_ != AppMode::kRide && mode_ != AppMode::kRideMenu) return;
  const int initial = choice_ && mode_ == AppMode::kRideMenu ? choice_->selected() : 0;
  base_ = Base::kRide;
  std::vector<ChoiceOption> options{
      {"Routes", active_route_name_.empty() ? "None" : "Following " + active_route_name_},
      {"Sensors", "Coming soon"},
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
  if (mode_ == AppMode::kRideMenu && ride_open() && e.press == Press::kShort) {
    // Mid-ride the menu is for touch: a short Start or Lap closes it and pauses or laps as
    // usual, so a menu opened by accident never costs a lap or a pause.
    close_choice();
    handle_ride(e, now);
    return;
  }
  if (mode_ == AppMode::kRideMenu && ride_open() && e.key == Key::kStart) {
    return;  // a long Start must not end the ride from under the menu
  }
  if ((mode_ == AppMode::kPowerConfirm || mode_ == AppMode::kRideMenu) && e.key == Key::kLap &&
      e.press == Press::kLong) {
    close_choice();
    return;
  }
  if (e.press != Press::kShort) return;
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
        case RideMenuItem::kRoutes:
          open_route_picker();
          break;
        case RideMenuItem::kSensors:
          break;  // nothing to pair yet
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
    case AppMode::kRoutePicker: {
      if (picker_has_stop_ && pick == 0) {
        stop_navigation();
        close_choice();
        break;
      }
      const int index = pick - (picker_has_stop_ ? 1 : 0);
      if (index < 0 || index >= static_cast<int>(picker_entries_.size())) {
        close_choice();  // "Close"
        break;
      }
      const RouteEntry& entry = picker_entries_[static_cast<std::size_t>(index)];
      if (picker_has_stop_ && entry.path == active_route_path_) {
        close_choice();  // already following it: reloading would reset the progress along it
        break;
      }
      if (!entry.readable || !follow(entry.path)) break;
      close_choice();
      break;
    }
    default:
      break;
  }
}

void App::load_choice(std::unique_ptr<ChoiceScreen> next, AppMode mode) {
  choice_input_at_ = last_now_;
  next->set_on_tap([this](int pick) {
    choice_input_at_ = last_now_;
    choose(pick, last_now_);
    refresh();
  });
  lv_screen_load(next->root());
  choice_ = std::move(next);
  mode_ = mode;
}

void App::show_base() {
  switch (base_) {
    case Base::kRide:
      lv_screen_load(screen_.root());
      mode_ = AppMode::kRide;
      break;
    case Base::kHome:
      if (!home_) {
        home_ = std::make_unique<HomeScreen>(theme_, utc_offset_min_);
        home_->set_on_tap([this](int option) {
          choose_home(option, last_now_);
          refresh();
        });
      }
      lv_screen_load(home_->root());
      mode_ = AppMode::kHome;
      break;
    case Base::kSettings:
      settings_->set_value(static_cast<int>(SettingsItem::kRoutes), route_value());
      lv_screen_load(settings_->root());
      mode_ = AppMode::kSettings;
      break;
    case Base::kSummary:
      lv_screen_load(summary_->root());
      mode_ = AppMode::kSummary;
      break;
  }
  choice_.reset();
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
  settings_.reset();
  summary_.reset();
}

void App::open_settings() {
  std::vector<SettingsRow> rows{
      {LV_SYMBOL_EYE_OPEN, "Brightness", std::to_string(brightness_pct_) + "%"},
      {LV_SYMBOL_TINT, "Theme", theme_ == ThemeMode::kDark ? "Dark" : "Light"},
      {LV_SYMBOL_GPS, "Routes", route_value()},
      {LV_SYMBOL_BLUETOOTH, "Sensors", "Coming soon"},
      {LV_SYMBOL_USB, "USB drive", usb_enter_ ? "Copy maps" : "Not here"},
      {LV_SYMBOL_POWER, "Turn off", ""},
  };
  settings_ = std::make_unique<SettingsScreen>(std::move(rows), theme_, utc_offset_min_);
  settings_->set_on_tap([this](int row) {
    choose_setting(row, last_now_);
    refresh();
  });
  base_ = Base::kSettings;
  close_choice();
  refresh();
}

void App::open_routes() { open_route_picker(); }

void App::set_backlight(Backlight* backlight, int brightness_pct) {
  backlight_ = backlight;
  brightness_pct_ = brightness_pct;
  if (backlight_ != nullptr) backlight_->set_pct(brightness_pct_);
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

std::string App::route_value() const { return active_route_name_.empty() ? "None" : active_route_name_; }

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
  std::string title = "Ride ended";
  summary_ride_.clear();
  if (recorder_ != nullptr) {
    const std::optional<std::string> path = recorder_->finish(engine_, now);
    title = path ? "Ride saved" : "Ride not saved";
    if (path) summary_ride_ = path->substr(path->rfind('/') + 1);
  }
  const RideSnapshot& s = engine_.snapshot();
  std::string subtitle;
  if (s.utc_s) subtitle = format_ride_start(*s.utc_s - s.elapsed_ms / 1000, utc_offset_min_);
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
  if (recorder_ != nullptr) recorder_->discard();
  after_ride();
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

void App::open_route_picker() {
  if (routes_ == nullptr) return;
  const Units u = engine_.profile().units;
  picker_entries_ = routes_->list();
  const std::size_t total_routes = picker_entries_.size();
  picker_has_stop_ = engine_.navigator() != nullptr;
  if (picker_entries_.size() > kMaxPickerRoutes) {
    const auto active = std::find_if(picker_entries_.begin(), picker_entries_.end(),
                                     [&](const RouteEntry& e) { return e.path == active_route_path_; });
    if (picker_has_stop_ && active != picker_entries_.end() &&
        active - picker_entries_.begin() >= static_cast<std::ptrdiff_t>(kMaxPickerRoutes)) {
      picker_entries_[kMaxPickerRoutes - 1] = *active;
    }
    picker_entries_.resize(kMaxPickerRoutes);
  }
  std::vector<ChoiceOption> options;
  if (picker_has_stop_) options.push_back({"Stop navigation", active_route_name_});
  // Never start on "Stop navigation": one Start press would end it. Start on the route being
  // followed, or on "Close".
  int initial = 0;
  for (std::size_t i = 0; i < picker_entries_.size(); ++i) {
    const RouteEntry& e = picker_entries_[i];
    if (picker_has_stop_ && !active_route_path_.empty() && e.path == active_route_path_) {
      initial = static_cast<int>(options.size());
    }
    options.push_back({e.name, e.readable ? route_detail(e.length_m, e.ascent_m, u) : "Can't read"});
  }
  const bool add_close = picker_entries_.empty() || (picker_has_stop_ && initial == 0);
  if (add_close) {
    if (picker_has_stop_) initial = static_cast<int>(options.size());
    options.push_back({"Close", ""});
  }
  std::string subtitle;
  if (picker_has_stop_) {
    subtitle = "Following " + active_route_name_;
  } else if (picker_entries_.empty()) {
    subtitle = "No routes yet. Send one from your phone.";
  } else if (total_routes > picker_entries_.size()) {
    subtitle = std::to_string(picker_entries_.size()) + " of " + std::to_string(total_routes) + " routes";
  } else {
    subtitle = std::to_string(picker_entries_.size()) +
               (picker_entries_.size() == 1 ? " route" : " routes");
  }
  auto next = std::make_unique<ChoiceScreen>("Routes", subtitle, std::move(options),
                                             picker_has_stop_ ? 0 : -1, theme_,
                                             "Tap, or Lap moves    hold Lap closes", initial);
  load_choice(std::move(next), AppMode::kRoutePicker);
}

void App::route_received(const std::string& path) {
  if (mode_ != AppMode::kRide && mode_ != AppMode::kRoutePicker && mode_ != AppMode::kHome &&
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
    if (e.key == Key::kLap) close_choice();
    return;
  }
  if (e.key == Key::kLap) {
    choice_->next();
    return;
  }
  choose(choice_->selected(), now);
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

void App::config_received(const std::string& file, Millis now) {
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
  if (alert_until_ && now >= *alert_until_) {
    screen_.hide_state_alert();
    alert_until_.reset();
  }
  if ((mode_ == AppMode::kRideMenu || mode_ == AppMode::kPowerConfirm) &&
      now - choice_input_at_ >= kIdleCloseMs) {
    close_choice();  // left open by a stray touch or press: back to what was there
  }
  // During a ride a route sent from a phone must not cover the data for long: after 10 s
  // the question closes as "Later" (the route stays in the list).
  if (mode_ == AppMode::kRouteReceived && engine_.snapshot().state != RideTimer::State::kIdle) {
    if (!received_since_) received_since_ = now;
    if (now - *received_since_ >= kReceivedTimeoutMs) close_choice();
  } else {
    received_since_.reset();
  }
  const int beeps = prompter_.update(engine_.snapshot(), now);
  if (beeps > 0 && buzzer_ != nullptr) buzzer_->beep(beeps);
  screen_.show_nav(prompter_.prompt(), engine_.profile().units);
  refresh();
}

void App::refresh() {
  screen_.set_route_loaded(engine_.navigator() != nullptr);
  const RideSnapshot& s = engine_.snapshot();
  if (mode_ == AppMode::kRide) screen_.update(s);
  if (mode_ == AppMode::kHome) home_->update(s, ride_detail());
  if (mode_ == AppMode::kSettings) settings_->update(s);
}

}  // namespace hog
