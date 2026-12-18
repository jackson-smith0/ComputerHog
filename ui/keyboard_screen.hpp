#pragma once

#include <lvgl.h>

#include <functional>
#include <string>

#include "ui/theme.hpp"

namespace hog {

// Types a Wi-Fi password on screen: the network's name, the text typed so far (shown, since
// it is easier to get right on a small screen) and a touch keyboard. The keyboard's tick key
// (or Start) joins; its close key (or a long Lap) goes back.
class KeyboardScreen {
 public:
  KeyboardScreen(const std::string& title, const std::string& initial, ThemeMode mode);
  ~KeyboardScreen();
  KeyboardScreen(const KeyboardScreen&) = delete;
  KeyboardScreen& operator=(const KeyboardScreen&) = delete;

  lv_obj_t* root() const { return root_; }
  std::string text() const;
  // For other fields than a Wi-Fi password: the label over the box ("Password"), the hint under
  // it, whether to hide what is typed (each character shows briefly), and the most characters.
  void set_field(const std::string& label, const std::string& hint, bool secret, int max_len);
  void set_text(const std::string& text);
  // Called with true and the text for "join", false for "back"; after LVGL has finished with the
  // key, so it may delete this screen.
  void set_on_done(std::function<void(bool, const std::string&)> f) { on_done_ = std::move(f); }

 private:
  static void on_ready(lv_event_t* e);
  static void on_cancel(lv_event_t* e);
  static void run_done(void* self);
  void finish(bool join);

  lv_obj_t* root_;
  lv_obj_t* text_area_;
  lv_obj_t* label_;
  lv_obj_t* hint_;
  lv_obj_t* keyboard_;
  std::function<void(bool, const std::string&)> on_done_;
  bool join_ = false;
  bool done_queued_ = false;
};

}  // namespace hog
