#pragma once

#include <lvgl.h>

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "core/sensors/sensor_manager.hpp"
#include "ui/theme.hpp"

namespace hog {

struct SensorTile {
  SensorKind kind = SensorKind::kHeartRate;
  std::string name;
  LinkState state = LinkState::kSearching;
  std::optional<int> battery_pct;
};

// The paired sensors as a grid of round symbols, one per sensor (a heart for heart rate, a
// lightning bolt for power, a chainring for speed and cadence), filled in orange while
// connected, with the name and the battery or state underneath. A "+" after them adds a
// sensor. Tapping a sensor chooses it, the arrow by the title goes back. With the buttons Lap
// moves (round to the first), Start chooses and a long Lap goes back.
class SensorsScreen {
 public:
  // Passed to the tap handler for the back arrow.
  static constexpr int kBack = -1;

  // `can_add` false shows the "+" dimmed, with "Full" under it (it can still be chosen).
  SensorsScreen(std::vector<SensorTile> tiles, bool can_add, const std::string& subtitle,
                ThemeMode mode, int initial = 0);
  ~SensorsScreen();
  SensorsScreen(const SensorsScreen&) = delete;
  SensorsScreen& operator=(const SensorsScreen&) = delete;

  lv_obj_t* root() const { return root_; }
  // The sensors, then "+": add_index() is the last.
  int count() const { return static_cast<int>(cells_.size()); }
  int add_index() const { return count() - 1; }
  void next();
  void select(int i);
  int selected() const { return selected_; }
  // What is written under symbol `i`, for tests.
  std::string name(int i) const;
  std::string status(int i) const;
  const std::string& subtitle() const { return subtitle_; }
  // Called with the cell tapped, or kBack; after LVGL has finished with the tap, so it may
  // delete this screen.
  void set_on_tap(std::function<void(int)> f) { on_tap_ = std::move(f); }

 private:
  struct Cell {
    lv_obj_t* box;     // the whole cell, the tap target
    lv_obj_t* circle;
    lv_obj_t* symbol;  // an image, or the "+" label
    lv_obj_t* name;
    lv_obj_t* status;
    bool connected;
    bool dim;
    bool is_label;
  };
  void paint();
  static void on_clicked(lv_event_t* e);
  static void run_tap(void* self);

  ThemeMode mode_;
  std::string subtitle_;
  int selected_ = 0;
  lv_obj_t* root_;
  lv_obj_t* back_;
  lv_obj_t* back_icon_;
  lv_obj_t* title_;
  lv_obj_t* subtitle_label_;
  lv_obj_t* hint_;
  std::vector<Cell> cells_;
  std::function<void(int)> on_tap_;
  int tapped_ = 0;
  bool tap_queued_ = false;
};

}  // namespace hog
