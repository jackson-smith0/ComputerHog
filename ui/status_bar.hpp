#pragma once

#include <lvgl.h>

#include "core/util/local_time.hpp"

#include <string>

#include "core/ride/snapshot.hpp"
#include "ui/theme.hpp"

namespace hog {

inline constexpr int kStatusBarH = 20;

// Top strip: clock on the left; GPS, Bluetooth and battery on the right.
class StatusBar {
 public:
  explicit StatusBar(lv_obj_t* parent);
  void set(const RideSnapshot& s, const LocalTime& local, const Palette& p);
  // The battery icon shown (an LV_SYMBOL_* string), for tests.
  const char* battery_symbol() const { return last_battery_symbol_; }

 private:
  lv_obj_t* bar_;
  lv_obj_t* clock_;
  lv_obj_t* gps_;
  lv_obj_t* ble_;
  lv_obj_t* battery_icon_;
  lv_obj_t* battery_pct_;
  std::string last_clock_, last_pct_;
  const char* last_battery_symbol_ = nullptr;
};

}  // namespace hog
