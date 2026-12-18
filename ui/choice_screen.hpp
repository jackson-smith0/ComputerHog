#pragma once

#include <lvgl.h>

#include <functional>
#include <string>
#include <vector>

#include "ui/theme.hpp"

namespace hog {

struct ChoiceOption {
  std::string text;
  std::string detail;  // optional second line, e.g. "82.4 km, 1240 m"
};

// A full-screen question with a list of large options. Tapping an option chooses it; with the
// buttons Lap moves down (round to the top) and Start chooses. Power is left to switching off.
// Used for "End ride?", "Discard?", the route list and the settings. Long lists scroll, by
// dragging or to keep the highlighted option in view.
class ChoiceScreen {
 public:
  static constexpr const char* kDefaultHint = "Tap, or Lap moves    Start chooses";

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
  // Moves the highlight one down, from the last option round to the first.
  void next();
  // Called with the option's index when it is tapped (after it is highlighted). It runs after
  // LVGL has finished with the tap, so it may delete this screen.
  void set_on_tap(std::function<void(int)> f) { on_tap_ = std::move(f); }
  // Highlights option `i` (clamped to the list).
  void select(int i);
  int selected() const { return selected_; }
  int option_count() const { return static_cast<int>(options_.size()); }
  const std::string& option_text(int i) const { return options_[static_cast<std::size_t>(i)].text; }
  const std::string& option_detail(int i) const { return options_[static_cast<std::size_t>(i)].detail; }
  const std::string& subtitle() const { return subtitle_; }
  // Puts `big` (digits and spaces, as a pairing code) in large accent figures under the
  // subtitle, and `note` (wrapped, may be empty) under it, moving the options down to make
  // room. With `big` empty the note takes the subtitle's place (leave the subtitle empty).
  void set_body(const std::string& big, const std::string& note);
  const std::string& body() const { return body_; }

 private:
  void paint();
  static void on_clicked(lv_event_t* e);
  static void run_tap(void* self);

  ThemeMode mode_;
  int alert_option_;
  int selected_ = 0;
  std::string subtitle_;
  std::string body_;
  std::vector<ChoiceOption> options_;
  lv_obj_t* root_;
  lv_obj_t* list_;
  std::vector<lv_obj_t*> boxes_;
  std::vector<lv_obj_t*> labels_;
  std::vector<lv_obj_t*> details_;
  std::function<void(int)> on_tap_;
  int tapped_ = -1;
  bool tap_queued_ = false;
};

}  // namespace hog
