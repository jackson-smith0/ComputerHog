#pragma once

#include <lvgl.h>

#include <string>

#include "ui/theme.hpp"

namespace hog {

// The startup screen, shown while the unit starts: Sir Loin waving (Jackson's GIF, see
// tools/splash), the ComputerHog name and the firmware version. The frames have a transparent
// background, so the same ones serve both themes.
class SplashScreen {
 public:
  SplashScreen(ThemeMode mode, const std::string& version);
  ~SplashScreen();
  SplashScreen(const SplashScreen&) = delete;
  SplashScreen& operator=(const SplashScreen&) = delete;

  lv_obj_t* root() const { return root_; }

  // Steps through the frames on an LVGL timer, at the GIF's own pace, over and over.
  void play();
  // Times the wave has been played to the end since play().
  int loops_done() const { return loops_; }
  // Shows one frame and stops the timer (for screenshots).
  void show_frame(int n);

  static int frame_count();
  // How long one wave takes, in milliseconds.
  static int loop_ms();

 private:
  static void on_timer(lv_timer_t* t);

  lv_obj_t* root_;
  lv_obj_t* picture_;
  lv_timer_t* timer_ = nullptr;
  int frame_ = 0;
  int loops_ = 0;
};

}  // namespace hog
