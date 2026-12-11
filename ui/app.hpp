#pragma once

#include "core/ride/ride_engine.hpp"
#include "hal/input.hpp"
#include <vector>

#include "ui/layout.hpp"
#include "ui/ride_screen.hpp"
#include "ui/theme.hpp"

namespace hog {

// Glue between buttons, the ride engine and the ride screen.
class App {
 public:
  App(RideEngine& engine, ThemeMode initial, int utc_offset_min = 0,
      std::vector<PageLayout> pages = default_pages());
  App(const App&) = delete;
  App& operator=(const App&) = delete;

  void handle(ButtonEvent e, Millis now);
  void refresh();
  RideScreen& ride_screen() { return screen_; }
  ThemeMode theme() const { return theme_; }

 private:
  RideEngine& engine_;
  ThemeMode theme_;
  RideScreen screen_;
};

}  // namespace hog
