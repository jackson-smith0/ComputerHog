#pragma once

namespace hog {

// The screen's backlight. The firmware drives the panel's PWM; the simulator has none.
class Backlight {
 public:
  virtual ~Backlight() = default;
  // 0 to 100.
  virtual void set_pct(int pct) = 0;
};

}  // namespace hog
