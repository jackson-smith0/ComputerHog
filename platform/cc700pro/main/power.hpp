// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// CPU clock scaling on the CC700 Pro (Phase 7). The CPU runs at 240 MHz while there is work
// that needs it and drops to 80 MHz the rest of the time. 80 is the lowest step that keeps the
// APB bus at 80 MHz, so the UARTs (GNSS, helper chip), the LCD bus, I2C and the backlight PWM
// see no clock change. Light sleep is not used: GNSS sentences arrive on a UART all the time
// and would be lost while asleep.

namespace hog::cc700 {

// Work that must run at full speed while it lasts. Each has its own lock so the ESP-IDF lock
// dump (esp_pm_dump_locks) shows who held the clock up.
enum class Boost { kMap, kScreen, kUpdate, kUsbDrive, kPhone, kSync, kCount };

struct PowerMode {
  int max_mhz = 240;
  int min_mhz = 240;  // the same as max_mhz when the clock does not scale
};

// Turns clock scaling on, or keeps the CPU at full speed all the time when `scale` is false
// (the computerhog/power/fixed-240mhz file, for comparing battery life). Call once, early.
PowerMode power_init(bool scale);
const PowerMode& power_mode();

// Holds the CPU at full speed until the matching boost_end. Calls nest. Safe from any task;
// does nothing when scaling is off.
void boost_begin(Boost b);
void boost_end(Boost b);

class BoostScope {
 public:
  explicit BoostScope(Boost b) : b_(b) { boost_begin(b_); }
  ~BoostScope() { boost_end(b_); }
  BoostScope(const BoostScope&) = delete;
  BoostScope& operator=(const BoostScope&) = delete;

 private:
  Boost b_;
};

}  // namespace hog::cc700
