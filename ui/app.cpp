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
  screen_.set_theme(theme_);
  lv_screen_load(screen_.root());
  refresh();
}

void App::handle(ButtonEvent e, Millis now) {
  switch (mode_) {
    case AppMode::kRide:
      handle_ride(e, now);
      break;
    case AppMode::kEndPrompt:
    case AppMode::kDiscardConfirm:
      handle_choice(e, now);
      break;
    case AppMode::kRoutePicker:
    case AppMode::kRouteReceived:
      handle_route_choice(e, now);
      break;
    case AppMode::kSummary:
      if (e.press != Press::kShort) break;
      if (e.key == Key::kPower) summary_->scroll(1);
      if (e.key == Key::kLap) summary_->scroll(-1);
      if (e.key == Key::kStart) {
        engine_.reset();
        back_to_ride();
      }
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
    case Action::kToggleTheme:
      theme_ = theme_ == ThemeMode::kDark ? ThemeMode::kLight : ThemeMode::kDark;
      screen_.set_theme(theme_);
      break;
    case Action::kLap: {
      engine_.lap(now);
      const RideSnapshot& s = engine_.snapshot();
      screen_.show_banner("LAP " + std::to_string(s.lap_number),
                          s.last_lap_ms ? format_duration(*s.last_lap_ms) : "");
      banner_until_ = now + kBannerMs;
      break;
    }
    case Action::kMenu:
      open_route_picker();
      break;
    case Action::kNone:
      break;
  }
}

void App::handle_choice(ButtonEvent e, Millis now) {
  if (e.press != Press::kShort) return;
  if (e.key == Key::kPower) {
    choice_->move(1);
    return;
  }
  if (e.key == Key::kLap) {
    choice_->move(-1);
    return;
  }
  const int pick = choice_->selected();
  if (mode_ == AppMode::kEndPrompt) {
    if (pick == kSaveOption) save(now);
    if (pick == kDiscardOption) open_discard_confirm();
    if (pick == kResumeOption) {
      engine_.resume(now);
      back_to_ride();
    }
  } else {
    if (pick == kConfirmDiscard) discard(now);
    if (pick == kKeepRide) open_end_prompt();
  }
}

void App::open_end_prompt() {
  const RideSnapshot& s = engine_.snapshot();
  const FormattedField dist = format_field(FieldId::kDistance, s, engine_.profile().units);
  auto next = std::make_unique<ChoiceScreen>(
      "End ride?", format_duration(s.moving_ms) + "  /  " + dist.value + " " + dist.unit,
      std::vector<std::string>{"Save ride", "Discard", "Resume"}, kDiscardOption, theme_);
  lv_screen_load(next->root());
  choice_ = std::move(next);
  mode_ = AppMode::kEndPrompt;
}

void App::open_discard_confirm() {
  auto next = std::make_unique<ChoiceScreen>("Discard this ride?", "It cannot be recovered.",
                                             std::vector<std::string>{"Discard", "Keep"},
                                             kConfirmDiscard, theme_);
  lv_screen_load(next->root());
  choice_ = std::move(next);
  mode_ = AppMode::kDiscardConfirm;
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
  lv_screen_load(summary_->root());
  choice_.reset();
  mode_ = AppMode::kSummary;
}

void App::discard(Millis now) {
  engine_.stop(now);
  if (recorder_ != nullptr) recorder_->discard();
  engine_.reset();
  back_to_ride();
}

void App::back_to_ride() {
  lv_screen_load(screen_.root());
  choice_.reset();
  summary_.reset();
  screen_.hide_banner();
  banner_until_.reset();
  screen_.hide_state_alert();
  alert_until_.reset();
  mode_ = AppMode::kRide;
  if (pending_received_) {
    const std::string path = *pending_received_;
    pending_received_.reset();
    open_route_received(path);
  }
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
                                             "Start chooses    hold Lap to close", initial);
  lv_screen_load(next->root());
  choice_ = std::move(next);
  mode_ = AppMode::kRoutePicker;
}

void App::route_received(const std::string& path) {
  if (mode_ != AppMode::kRide && mode_ != AppMode::kRoutePicker) {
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
      riding ? "Power moves    hold Start chooses" : ChoiceScreen::kDefaultHint, kLater);
  lv_screen_load(next->root());
  choice_ = std::move(next);
  mode_ = AppMode::kRouteReceived;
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
    // it as "Later" and pauses or laps as usual. Power moves, a long Start chooses.
    if (e.press == Press::kShort && (e.key == Key::kStart || e.key == Key::kLap)) {
      back_to_ride();
      handle_ride(e, now);
      return;
    }
    if (e.press == Press::kShort) {  // Power
      choice_->select((choice_->selected() + 1) % choice_->option_count());
      return;
    }
    if (e.key == Key::kStart) {
      if (choice_->selected() == kNavigate) follow(received_path_);
    }
    back_to_ride();  // long Start chose; long Lap or Power closes
    return;
  }
  if (e.press == Press::kLong) {
    if (e.key == Key::kLap || e.key == Key::kPower) back_to_ride();
    return;
  }
  if (e.key == Key::kPower) {
    choice_->move(1);
    return;
  }
  if (e.key == Key::kLap) {
    choice_->move(-1);
    return;
  }
  const int pick = choice_->selected();
  if (mode_ == AppMode::kRouteReceived) {
    if (pick == kNavigate) follow(received_path_);
    back_to_ride();
    return;
  }
  if (picker_has_stop_ && pick == 0) {
    stop_navigation();
    back_to_ride();
    return;
  }
  const int index = pick - (picker_has_stop_ ? 1 : 0);
  if (index < 0 || index >= static_cast<int>(picker_entries_.size())) {
    back_to_ride();  // "Close"
    return;
  }
  const RouteEntry& entry = picker_entries_[static_cast<std::size_t>(index)];
  if (picker_has_stop_ && entry.path == active_route_path_) {
    back_to_ride();  // already following it: reloading would reset the progress along it
    return;
  }
  if (!entry.readable || !follow(entry.path)) return;
  back_to_ride();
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
  // During a ride a route sent from a phone must not cover the data for long: after 10 s
  // the question closes as "Later" (the route stays in the list).
  if (mode_ == AppMode::kRouteReceived && engine_.snapshot().state != RideTimer::State::kIdle) {
    if (!received_since_) received_since_ = now;
    if (now - *received_since_ >= kReceivedTimeoutMs) back_to_ride();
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
  if (mode_ == AppMode::kRide) screen_.update(engine_.snapshot());
}

}  // namespace hog
