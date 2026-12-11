#include "ui/app.hpp"

#include <utility>

namespace hog {
namespace {

constexpr Millis kBannerMs = 3000;

enum EndOption { kSaveOption, kDiscardOption, kResumeOption };
enum DiscardOption { kConfirmDiscard, kKeepRide };

}  // namespace

App::App(RideEngine& engine, ThemeMode initial, int utc_offset_min, std::vector<PageLayout> pages,
         Recorder* recorder, Buzzer* buzzer)
    : engine_(engine),
      theme_(initial),
      utc_offset_min_(utc_offset_min),
      recorder_(recorder),
      buzzer_(buzzer),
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
  refresh();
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
  if (recorder_ != nullptr) title = recorder_->finish(engine_, now) ? "Ride saved" : "Ride not saved";
  const RideSnapshot& s = engine_.snapshot();
  std::string subtitle;
  if (s.utc_s) subtitle = format_ride_start(*s.utc_s - s.elapsed_ms / 1000, utc_offset_min_);
  summary_ = std::make_unique<SummaryScreen>(title, subtitle, s, engine_.laps(),
                                             engine_.profile().units, theme_);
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
  mode_ = AppMode::kRide;
}

void App::tick(Millis now) {
  if (recorder_ != nullptr && mode_ != AppMode::kSummary) recorder_->on_tick(engine_, now);
  if (banner_until_ && now >= *banner_until_) {
    screen_.hide_banner();
    banner_until_.reset();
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
