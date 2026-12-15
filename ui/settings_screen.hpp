#pragma once

#include <lvgl.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/ride/snapshot.hpp"
#include "ui/status_bar.hpp"
#include "ui/theme.hpp"

namespace hog {

struct SettingsRow {
  const char* icon;  // an LV_SYMBOL_* from the Montserrat font
  std::string label;
  std::string value;  // shown on the right, may be empty
};

// The settings list: one row per setting with its current value on the right. Tapping a row
// chooses it, tapping the arrow by the title goes back. With the buttons Lap moves down (round
// to the top), Start chooses and a long Lap goes back.
class SettingsScreen {
 public:
  // Passed to the tap handler for the back arrow.
  static constexpr int kBack = -1;

  SettingsScreen(std::string title, std::vector<SettingsRow> rows, ThemeMode mode,
                 const LocalTime* local);
  ~SettingsScreen();
  SettingsScreen(const SettingsScreen&) = delete;
  SettingsScreen& operator=(const SettingsScreen&) = delete;

  lv_obj_t* root() const { return root_; }
  void set_theme(ThemeMode mode);
  void update(const RideSnapshot& s);
  // The Wi-Fi icon in the status bar, shown while joined to a network.
  StatusBar& status_bar() { return *status_; }
  const StatusBar& status_bar() const { return *status_; }
  void set_value(int row, const std::string& value);
  void next();
  void select(int row);
  int selected() const { return selected_; }
  int row_count() const { return static_cast<int>(rows_.size()); }
  const std::string& label(int row) const { return rows_[static_cast<std::size_t>(row)].label; }
  const std::string& value(int row) const { return rows_[static_cast<std::size_t>(row)].value; }
  // Called with the row tapped, or kBack; after LVGL has finished with the tap.
  void set_on_tap(std::function<void(int)> f) { on_tap_ = std::move(f); }

 private:
  void paint();
  static void on_clicked(lv_event_t* e);
  static void run_tap(void* self);

  ThemeMode mode_;
  const LocalTime* local_;
  int selected_ = 0;
  std::vector<SettingsRow> rows_;
  lv_obj_t* root_;
  std::unique_ptr<StatusBar> status_;
  lv_obj_t* back_;
  lv_obj_t* back_icon_;
  lv_obj_t* title_;
  lv_obj_t* list_;
  lv_obj_t* hint_;
  std::vector<lv_obj_t*> boxes_, icons_, labels_, values_;
  std::function<void(int)> on_tap_;
  int tapped_ = 0;
  bool tap_queued_ = false;
};

}  // namespace hog
