#pragma once

#include <lvgl.h>

#include <string>
#include <vector>

#include "ui/theme.hpp"

namespace hog {

struct ChoiceOption {
  std::string text;
  std::string detail;  // optional second line, e.g. "82.4 km, 1240 m"
};

// A full-screen question with a list of large options, driven by the buttons: Power moves
// down, Lap moves up, Start chooses. Used for "End ride?", "Discard?" and the route list.
// Long lists scroll to keep the highlighted option in view.
class ChoiceScreen {
 public:
  static constexpr const char* kDefaultHint = "Power and Lap move    Start chooses";

  // `alert_option` (or -1) is drawn in the alert colour when highlighted.
  ChoiceScreen(const std::string& title, const std::string& subtitle,
               std::vector<std::string> options, int alert_option, ThemeMode mode);
  // `initial` is the option highlighted at first.
  ChoiceScreen(const std::string& title, const std::string& subtitle,
               std::vector<ChoiceOption> options, int alert_option, ThemeMode mode,
               const std::string& hint = kDefaultHint, int initial = 0);
  ~ChoiceScreen();
  ChoiceScreen(const ChoiceScreen&) = delete;
  ChoiceScreen& operator=(const ChoiceScreen&) = delete;

  lv_obj_t* root() const { return root_; }
  // Moves the highlight by `delta`, stopping at the first and last option.
  void move(int delta);
  // Highlights option `i` (clamped to the list).
  void select(int i);
  int selected() const { return selected_; }
  int option_count() const { return static_cast<int>(options_.size()); }
  const std::string& option_text(int i) const { return options_[static_cast<std::size_t>(i)].text; }
  const std::string& option_detail(int i) const { return options_[static_cast<std::size_t>(i)].detail; }
  const std::string& subtitle() const { return subtitle_; }

 private:
  void paint();

  ThemeMode mode_;
  int alert_option_;
  int selected_ = 0;
  std::string subtitle_;
  std::vector<ChoiceOption> options_;
  lv_obj_t* root_;
  lv_obj_t* list_;
  std::vector<lv_obj_t*> boxes_;
  std::vector<lv_obj_t*> labels_;
  std::vector<lv_obj_t*> details_;
};

}  // namespace hog
