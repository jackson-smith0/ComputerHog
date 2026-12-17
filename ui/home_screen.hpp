#pragma once

#include <lvgl.h>

#include <functional>
#include <memory>
#include <string>

#include "core/ride/snapshot.hpp"
#include "ui/status_bar.hpp"
#include "ui/theme.hpp"

namespace hog {

// The first screen after switching on: the ComputerHog name with Sir Loin, a large Ride button
// and smaller Routes and Settings buttons. Tapping a button chooses it; with the buttons Lap
// moves down (round to the top) and Start chooses. Ride is highlighted at first, so one Start
// press gets to the ride.
class HomeScreen {
 public:
  enum Option { kRide = 0, kRoutes = 1, kSettings = 2 };

  HomeScreen(ThemeMode mode, const LocalTime* local);
  ~HomeScreen();
  HomeScreen(const HomeScreen&) = delete;
  HomeScreen& operator=(const HomeScreen&) = delete;

  lv_obj_t* root() const { return root_; }
  void set_theme(ThemeMode mode);
  // Clock, battery and date from the snapshot; `ride_detail` is the line under "Ride".
  void update(const RideSnapshot& s, const std::string& ride_detail);
  // The text at the right of Routes, such as "8 saved".
  void set_routes_value(const std::string& value);
  const std::string& routes_value() const { return routes_value_; }
  // The Wi-Fi icon in the status bar, shown while joined to a network.
  StatusBar& status_bar() { return *status_; }
  const StatusBar& status_bar() const { return *status_; }
  void next() { select((selected_ + 1) % 3); }
  void select(int option);
  int selected() const { return selected_; }
  const std::string& date_text() const { return date_; }
  const std::string& ride_detail() const { return detail_; }
  // Called with the option tapped, after LVGL has finished with the tap (it may delete this
  // screen).
  void set_on_tap(std::function<void(int)> f) { on_tap_ = std::move(f); }

 private:
  void paint();
  static void on_clicked(lv_event_t* e);
  static void run_tap(void* self);

  ThemeMode mode_;
  const LocalTime* local_;
  int selected_ = kRide;
  std::string date_;
  std::string detail_;
  std::string routes_value_;
  lv_obj_t* root_;
  std::unique_ptr<StatusBar> status_;
  lv_obj_t* name_a_;
  lv_obj_t* name_b_;
  lv_obj_t* date_label_;
  lv_obj_t* ride_;
  lv_obj_t* ride_icon_;
  lv_obj_t* ride_label_;
  lv_obj_t* ride_detail_;
  lv_obj_t* routes_;
  lv_obj_t* routes_icon_;
  lv_obj_t* routes_line_;
  lv_obj_t* routes_dot_;
  lv_obj_t* routes_label_;
  lv_obj_t* routes_value_label_;
  lv_obj_t* routes_arrow_;
  lv_obj_t* settings_;
  lv_obj_t* settings_icon_;
  lv_obj_t* settings_label_;
  lv_obj_t* settings_arrow_;
  lv_obj_t* hint_;
  std::function<void(int)> on_tap_;
  int tapped_ = -1;
  bool tap_queued_ = false;
};

// "Tuesday 15 Dec" for the local day of `unix_s`.
std::string format_home_date(std::int64_t unix_s, const LocalTime& local);

}  // namespace hog
