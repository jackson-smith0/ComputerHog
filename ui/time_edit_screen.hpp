#pragma once

#include <lvgl.h>

#include <array>
#include <cstdint>
#include <functional>
#include <string>

#include "ui/theme.hpp"

namespace hog {

// Setting the date and time by hand: one row each for the day, month, year, hour and minute
// with - and + to tap, then Save or Cancel. With the buttons Lap moves to the next row (Save
// is last), Start adds one (or saves) and a long Lap cancels.
class TimeEditScreen {
 public:
  enum Field { kDay, kMonth, kYear, kHour, kMinute, kFieldCount };
  static constexpr int kSaveRow = kFieldCount;

  // `local_s` is the local time to start from, as Unix seconds (shifted by the zone offset).
  TimeEditScreen(std::int64_t local_s, bool clock_24h, ThemeMode mode);
  ~TimeEditScreen();
  TimeEditScreen(const TimeEditScreen&) = delete;
  TimeEditScreen& operator=(const TimeEditScreen&) = delete;

  lv_obj_t* root() const { return root_; }
  // Adds `delta` to a field, wrapping within its range (the year stays within 2024 to 2099).
  void step(int field, int delta);
  void next_row();
  int selected() const { return selected_; }
  int value(int field) const { return values_[static_cast<std::size_t>(field)]; }
  // The chosen local time as Unix seconds (shifted by the zone offset), seconds at 0.
  std::int64_t local_seconds() const;
  // Called after LVGL has finished with the tap that saved (true) or cancelled (false).
  void set_on_done(std::function<void(bool)> f) { on_done_ = std::move(f); }

 private:
  void paint();
  void show_values();
  static void on_clicked(lv_event_t* e);
  static void run_done(void* self);

  ThemeMode mode_;
  bool clock_24h_;
  int selected_ = 0;
  std::array<int, kFieldCount> values_{};
  lv_obj_t* root_;
  lv_obj_t* summary_;
  lv_obj_t* hint_;
  std::array<lv_obj_t*, kFieldCount> rows_{}, labels_{}, value_labels_{}, minus_{}, plus_{};
  lv_obj_t* save_;
  lv_obj_t* save_label_;
  lv_obj_t* cancel_;
  lv_obj_t* cancel_label_;
  std::function<void(bool)> on_done_;
  bool done_saved_ = false;
  bool done_queued_ = false;
};

}  // namespace hog
