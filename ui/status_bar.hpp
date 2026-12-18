#pragma once

#include <lvgl.h>

#include "core/util/local_time.hpp"

#include <string>

#include "core/ride/snapshot.hpp"
#include "ui/theme.hpp"

namespace hog {

inline constexpr int kStatusBarH = 20;

// Top strip: clock on the left; the phone (only while one is connected), Wi-Fi (only while
// joined to a network), GPS, Bluetooth and battery on the right.
class StatusBar {
 public:
  explicit StatusBar(lv_obj_t* parent);
  void set(const RideSnapshot& s, const LocalTime& local, const Palette& p);
  void set_wifi(bool joined);
  bool wifi_shown() const { return wifi_shown_; }
  // The phone icon, while a paired phone is connected.
  void set_phone(bool connected);
  bool phone_shown() const { return phone_shown_; }
  // The battery icon shown (an LV_SYMBOL_* string), for tests.
  const char* battery_symbol() const { return last_battery_symbol_; }

 private:
  lv_obj_t* bar_;
  lv_obj_t* clock_;
  lv_obj_t* wifi_;
  lv_obj_t* phone_;
  lv_obj_t* gps_;
  lv_obj_t* ble_;
  lv_obj_t* battery_icon_;
  lv_obj_t* battery_pct_;
  std::string last_clock_, last_pct_;
  const char* last_battery_symbol_ = nullptr;
  bool wifi_shown_ = false;
  bool phone_shown_ = false;
};

}  // namespace hog
