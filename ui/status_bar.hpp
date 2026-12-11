#pragma once

#include <lvgl.h>

#include <string>

#include "core/ride/snapshot.hpp"
#include "ui/theme.hpp"

namespace hog {

inline constexpr int kStatusBarH = 20;

// Top strip: clock on the left; GPS, Bluetooth and battery on the right.
class StatusBar {
 public:
  explicit StatusBar(lv_obj_t* parent);
  void set(const RideSnapshot& s, int utc_offset_min, const Palette& p);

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
