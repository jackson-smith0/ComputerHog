#include "ui/keyboard_screen.hpp"

#include <cstdint>

#include "ui/fonts/fonts.hpp"

namespace hog {
namespace {

constexpr int kScreenW = 240;
constexpr int kScreenH = 320;
constexpr int kMargin = 12;
constexpr int kKeyboardH = 176;

// Key maps sized for 240 px, without the cursor and new line keys a password does not need.
// Letter keys are 2 units wide. "ABC", "abc" and "1#" switch pages (LVGL's own names), "#+="
// switches to the second page of symbols (handled here).
constexpr const char* kMoreSymbols = "#+=";
// A key `units` wide; C() for a control key (drawn darker, no repeat).
constexpr lv_buttonmatrix_ctrl_t K(int units) { return static_cast<lv_buttonmatrix_ctrl_t>(units); }
constexpr lv_buttonmatrix_ctrl_t C(int units) {
  return static_cast<lv_buttonmatrix_ctrl_t>(units | LV_BUTTONMATRIX_CTRL_NO_REPEAT |
                                             LV_BUTTONMATRIX_CTRL_CLICK_TRIG | LV_BUTTONMATRIX_CTRL_CHECKED);
}

const char* const kLowerMap[] = {
    "q", "w", "e", "r", "t", "y", "u", "i", "o", "p", "\n",
    "a", "s", "d", "f", "g", "h", "j", "k", "l", LV_SYMBOL_BACKSPACE, "\n",
    "ABC", "z", "x", "c", "v", "b", "n", "m", ".", "\n",
    "1#", LV_SYMBOL_KEYBOARD, " ", LV_SYMBOL_OK, ""};
const char* const kUpperMap[] = {
    "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "\n",
    "A", "S", "D", "F", "G", "H", "J", "K", "L", LV_SYMBOL_BACKSPACE, "\n",
    "abc", "Z", "X", "C", "V", "B", "N", "M", ".", "\n",
    "1#", LV_SYMBOL_KEYBOARD, " ", LV_SYMBOL_OK, ""};
const char* const kSymbolMap[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "\n",
    "@", "#", "$", "%", "&", "*", "-", "_", "+", LV_SYMBOL_BACKSPACE, "\n",
    kMoreSymbols, "!", "?", "/", ":", ";", "'", "\"", ".", "\n",
    "abc", LV_SYMBOL_KEYBOARD, " ", LV_SYMBOL_OK, ""};
const char* const kMoreSymbolMap[] = {
    "[", "]", "{", "}", "(", ")", "<", ">", "^", "~", "\n",
    "\\", "|", "`", "=", ",", "1", "2", "3", "4", LV_SYMBOL_BACKSPACE, "\n",
    "1#", "5", "6", "7", "8", "9", "0", "\n",
    "abc", LV_SYMBOL_KEYBOARD, " ", LV_SYMBOL_OK, ""};

// Widths and flags, one per key, in the same order.
const lv_buttonmatrix_ctrl_t kLetterCtrl[] = {
    K(2), K(2), K(2), K(2), K(2), K(2), K(2), K(2), K(2), K(2),
    K(2), K(2), K(2), K(2), K(2), K(2), K(2), K(2), K(2), C(3),
    C(3), K(2), K(2), K(2), K(2), K(2), K(2), K(2), K(2),
    C(3), C(3), K(8), C(4)};
const lv_buttonmatrix_ctrl_t kMoreSymbolCtrl[] = {
    K(2), K(2), K(2), K(2), K(2), K(2), K(2), K(2), K(2), K(2),
    K(2), K(2), K(2), K(2), K(2), K(2), K(2), K(2), K(2), C(3),
    C(3), K(2), K(2), K(2), K(2), K(2), K(2),
    C(3), C(3), K(8), C(4)};

void on_key(lv_event_t* e) {
  lv_obj_t* kb = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
  const std::uint32_t id = lv_buttonmatrix_get_selected_button(kb);
  if (id == LV_BUTTONMATRIX_BUTTON_NONE) return;
  const char* txt = lv_buttonmatrix_get_button_text(kb, id);
  if (txt != nullptr && lv_strcmp(txt, kMoreSymbols) == 0) {
    lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_USER_1);
    return;
  }
  lv_keyboard_def_event_cb(e);
}

}  // namespace

KeyboardScreen::KeyboardScreen(const std::string& title, const std::string& initial, ThemeMode mode) {
  const Palette& p = palette(mode);
  root_ = lv_obj_create(nullptr);
  lv_obj_remove_style_all(root_);
  lv_obj_set_scrollable(root_, false);
  lv_obj_set_size(root_, kScreenW, kScreenH);
  lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(root_, p.bg, 0);

  lv_obj_t* t = lv_label_create(root_);
  lv_obj_set_style_text_font(t, &hog_text_18, 0);
  lv_obj_set_style_text_color(t, p.text, 0);
  lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_size(t, kScreenW - 2 * kMargin, lv_font_get_line_height(&hog_text_18));
  lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_text(t, title.c_str());
  lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 14);

  lv_obj_t* s = label_ = lv_label_create(root_);
  lv_obj_set_style_text_font(s, &hog_text_12, 0);
  lv_obj_set_style_text_color(s, p.text_muted, 0);
  lv_label_set_text(s, "Password");
  lv_obj_align(s, LV_ALIGN_TOP_MID, 0, 42);

  text_area_ = lv_textarea_create(root_);
  lv_obj_set_size(text_area_, kScreenW - 2 * kMargin, 42);
  lv_obj_align(text_area_, LV_ALIGN_TOP_MID, 0, 62);
  lv_textarea_set_one_line(text_area_, true);
  lv_textarea_set_max_length(text_area_, 63);
  lv_obj_set_style_text_font(text_area_, &hog_text_18, 0);
  lv_obj_set_style_bg_color(text_area_, p.surface, 0);
  lv_obj_set_style_bg_opa(text_area_, LV_OPA_COVER, 0);
  lv_obj_set_style_text_color(text_area_, p.text, 0);
  lv_obj_set_style_border_color(text_area_, p.accent, 0);
  lv_obj_set_style_border_width(text_area_, 2, 0);
  lv_obj_set_style_radius(text_area_, 10, 0);
  lv_obj_set_style_bg_color(text_area_, p.accent, LV_PART_CURSOR);
  lv_textarea_set_text(text_area_, initial.c_str());

  lv_obj_t* hint = hint_ = lv_label_create(root_);
  lv_obj_set_style_text_font(hint, &hog_text_12, 0);
  lv_obj_set_style_text_color(hint, p.text_muted, 0);
  lv_label_set_text(hint, "Tick or Start joins    hold Lap goes back");
  lv_obj_align(hint, LV_ALIGN_TOP_MID, 0, 114);

  keyboard_ = lv_keyboard_create(root_);
  lv_obj_set_size(keyboard_, kScreenW, kKeyboardH);
  lv_obj_align(keyboard_, LV_ALIGN_BOTTOM_MID, 0, 0);
  lv_obj_set_style_bg_color(keyboard_, p.bg, 0);
  lv_obj_set_style_pad_all(keyboard_, 2, 0);
  lv_obj_set_style_pad_gap(keyboard_, 3, 0);
  lv_obj_set_style_bg_color(keyboard_, p.surface, LV_PART_ITEMS);
  lv_obj_set_style_text_color(keyboard_, p.text, LV_PART_ITEMS);
  lv_obj_set_style_radius(keyboard_, 6, LV_PART_ITEMS);
  lv_obj_set_style_bg_color(keyboard_, p.divider, static_cast<lv_style_selector_t>(LV_PART_ITEMS) | LV_STATE_CHECKED);
  lv_obj_set_style_text_color(keyboard_, p.text, static_cast<lv_style_selector_t>(LV_PART_ITEMS) | LV_STATE_CHECKED);
  lv_obj_set_style_bg_color(keyboard_, p.accent, static_cast<lv_style_selector_t>(LV_PART_ITEMS) | LV_STATE_PRESSED);
  lv_obj_set_style_text_color(keyboard_, lv_color_hex(0xFFFFFF), static_cast<lv_style_selector_t>(LV_PART_ITEMS) | LV_STATE_PRESSED);
  // The maps are shared by every keyboard; setting them again is harmless.
  lv_keyboard_set_map(keyboard_, LV_KEYBOARD_MODE_TEXT_LOWER, kLowerMap, kLetterCtrl);
  lv_keyboard_set_map(keyboard_, LV_KEYBOARD_MODE_TEXT_UPPER, kUpperMap, kLetterCtrl);
  lv_keyboard_set_map(keyboard_, LV_KEYBOARD_MODE_SPECIAL, kSymbolMap, kLetterCtrl);
  lv_keyboard_set_map(keyboard_, LV_KEYBOARD_MODE_USER_1, kMoreSymbolMap, kMoreSymbolCtrl);
  lv_keyboard_set_mode(keyboard_, LV_KEYBOARD_MODE_TEXT_LOWER);
  lv_obj_remove_event_cb(keyboard_, lv_keyboard_def_event_cb);
  lv_obj_add_event_cb(keyboard_, on_key, LV_EVENT_VALUE_CHANGED, nullptr);
  lv_keyboard_set_textarea(keyboard_, text_area_);
  lv_obj_add_event_cb(keyboard_, on_ready, LV_EVENT_READY, this);
  lv_obj_add_event_cb(keyboard_, on_cancel, LV_EVENT_CANCEL, this);
}

KeyboardScreen::~KeyboardScreen() {
  if (done_queued_) lv_async_call_cancel(run_done, this);
  if (root_ != nullptr) lv_obj_delete(root_);
}

void KeyboardScreen::set_field(const std::string& label, const std::string& hint, bool secret, int max_len) {
  lv_label_set_text(label_, label.c_str());
  lv_obj_align(label_, LV_ALIGN_TOP_MID, 0, 42);
  lv_label_set_text(hint_, hint.c_str());
  lv_obj_align(hint_, LV_ALIGN_TOP_MID, 0, 114);
  lv_textarea_set_password_mode(text_area_, secret);
  lv_textarea_set_max_length(text_area_, static_cast<std::uint32_t>(max_len));
}

std::string KeyboardScreen::text() const { return lv_textarea_get_text(text_area_); }

void KeyboardScreen::set_text(const std::string& text) { lv_textarea_set_text(text_area_, text.c_str()); }

void KeyboardScreen::on_ready(lv_event_t* e) {
  static_cast<KeyboardScreen*>(lv_event_get_user_data(e))->finish(true);
}

void KeyboardScreen::on_cancel(lv_event_t* e) {
  static_cast<KeyboardScreen*>(lv_event_get_user_data(e))->finish(false);
}

void KeyboardScreen::finish(bool join) {
  join_ = join;
  // The handler closes this screen, which must not happen inside LVGL's own event.
  if (on_done_ && !done_queued_) {
    done_queued_ = true;
    lv_async_call(run_done, this);
  }
}

void KeyboardScreen::run_done(void* p) {
  auto* self = static_cast<KeyboardScreen*>(p);
  self->done_queued_ = false;
  if (self->on_done_) {
    const auto f = self->on_done_;  // the call may delete this screen
    f(self->join_, self->text());
  }
}

}  // namespace hog
