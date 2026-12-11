#pragma once

#include <lvgl.h>

#include <string>
#include <vector>

#include "ui/theme.hpp"

namespace hog {

// A full-screen question with a short list of large options, driven by the buttons:
// Power moves down, Lap moves up, Start chooses. Used for "End ride?" and "Discard?".
class ChoiceScreen {
 public:
  // `alert_option` (or -1) is drawn in the alert colour when highlighted.
  ChoiceScreen(const std::string& title, const std::string& subtitle,
               std::vector<std::string> options, int alert_option, ThemeMode mode);
  ~ChoiceScreen();
  ChoiceScreen(const ChoiceScreen&) = delete;
  ChoiceScreen& operator=(const ChoiceScreen&) = delete;

  lv_obj_t* root() const { return root_; }
  // Moves the highlight by `delta`, stopping at the first and last option.
  void move(int delta);
  int selected() const { return selected_; }

 private:
  void paint();

  ThemeMode mode_;
  int alert_option_;
  int selected_ = 0;
  lv_obj_t* root_;
  std::vector<lv_obj_t*> boxes_;
  std::vector<lv_obj_t*> labels_;
};

}  // namespace hog
