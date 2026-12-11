#include "ui/app.hpp"

#include <utility>

namespace hog {

App::App(RideEngine& engine, ThemeMode initial, int utc_offset_min, std::vector<PageLayout> pages)
    : engine_(engine),
      theme_(initial),
      screen_(std::move(pages), engine.profile().units, utc_offset_min) {
  screen_.set_theme(theme_);
  lv_screen_load(screen_.root());
  refresh();
}

void App::handle(ButtonEvent e, Millis now) {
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
      engine_.stop(now);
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
    case Action::kLap:
      engine_.lap(now);
      break;
    case Action::kMenu:
    case Action::kNone:
      break;
  }
  refresh();
}

void App::refresh() { screen_.update(engine_.snapshot()); }

}  // namespace hog
