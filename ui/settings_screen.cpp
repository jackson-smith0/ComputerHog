#include "ui/settings_screen.hpp"

#include <algorithm>

#include "ui/fonts/fonts.hpp"

namespace hog {
namespace {

constexpr int kScreenW = 240;
constexpr int kScreenH = 320;
constexpr int kMargin = 12;
constexpr int kListTop = 66;
constexpr int kListBottom = 290;  // above the hint
constexpr int kRowH = 40;
constexpr int kRowGap = 4;

lv_obj_t* make_label(lv_obj_t* parent, const lv_font_t* font, const char* text) {
  lv_obj_t* l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, 0);
  lv_label_set_text(l, text);
  return l;
}

}  // namespace

SettingsScreen::SettingsScreen(std::string title, std::vector<SettingsRow> rows, ThemeMode mode,
                               const LocalTime* local)
    : mode_(mode), local_(local), rows_(std::move(rows)) {
  root_ = lv_obj_create(nullptr);
  lv_obj_remove_style_all(root_);
  lv_obj_set_scrollable(root_, false);
  lv_obj_set_size(root_, kScreenW, kScreenH);
  lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, 0);
  status_ = std::make_unique<StatusBar>(root_);

  // The arrow and title together are one large target for going back.
  back_ = lv_obj_create(root_);
  lv_obj_remove_style_all(back_);
  lv_obj_set_scrollable(back_, false);
  lv_obj_set_pos(back_, 0, 22);
  lv_obj_set_size(back_, 150, 40);
  lv_obj_set_clickable(back_, true);
  lv_obj_add_event_cb(back_, on_clicked, LV_EVENT_CLICKED, this);
  back_icon_ = make_label(back_, &lv_font_montserrat_14, LV_SYMBOL_LEFT);
  lv_obj_align(back_icon_, LV_ALIGN_LEFT_MID, 14, 0);
  title_ = make_label(back_, &hog_text_18, title.c_str());
  lv_obj_align(title_, LV_ALIGN_LEFT_MID, 34, 0);

  list_ = lv_obj_create(root_);
  lv_obj_remove_style_all(list_);
  lv_obj_set_pos(list_, 0, kListTop);
  lv_obj_set_size(list_, kScreenW, kListBottom - kListTop);
  lv_obj_set_scrollbar_mode(list_, LV_SCROLLBAR_MODE_OFF);
  lv_obj_set_scroll_dir(list_, LV_DIR_VER);
  for (std::size_t i = 0; i < rows_.size(); ++i) {
    lv_obj_t* box = lv_obj_create(list_);
    lv_obj_remove_style_all(box);
    lv_obj_set_scrollable(box, false);
    lv_obj_set_size(box, kScreenW - 2 * kMargin, kRowH);
    lv_obj_set_pos(box, kMargin, static_cast<int>(i) * (kRowH + kRowGap));
    lv_obj_set_style_radius(box, 10, 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_clickable(box, true);
    lv_obj_add_event_cb(box, on_clicked, LV_EVENT_CLICKED, this);
    lv_obj_t* icon = make_label(box, &lv_font_montserrat_14, rows_[i].icon);
    lv_obj_align(icon, LV_ALIGN_LEFT_MID, 12, 0);
    lv_obj_t* label = make_label(box, &hog_text_14, rows_[i].label.c_str());
    lv_obj_align(label, LV_ALIGN_LEFT_MID, 38, 0);
    lv_obj_t* value = make_label(box, &hog_text_14, rows_[i].value.c_str());
    lv_label_set_long_mode(value, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(value, 100);
    lv_obj_set_style_text_align(value, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align(value, LV_ALIGN_RIGHT_MID, -12, 0);
    boxes_.push_back(box);
    icons_.push_back(icon);
    labels_.push_back(label);
    values_.push_back(value);
  }

  hint_ = make_label(root_, &hog_text_12, "Tap, or Lap moves    Start chooses");
  lv_obj_align(hint_, LV_ALIGN_BOTTOM_MID, 0, -12);
  select(0);
}

SettingsScreen::~SettingsScreen() {
  if (tap_queued_) lv_async_call_cancel(run_tap, this);
  status_.reset();
  if (root_ != nullptr) lv_obj_delete(root_);
}

void SettingsScreen::set_theme(ThemeMode mode) {
  mode_ = mode;
  paint();
}

void SettingsScreen::update(const RideSnapshot& s) { status_->set(s, *local_, palette(mode_)); }

void SettingsScreen::set_value(int row, const std::string& value) {
  if (row < 0 || row >= row_count()) return;
  const auto i = static_cast<std::size_t>(row);
  if (rows_[i].value == value) return;
  rows_[i].value = value;
  lv_label_set_text(values_[i], value.c_str());
}

void SettingsScreen::next() {
  if (rows_.empty()) return;
  select((selected_ + 1) % row_count());
}

void SettingsScreen::select(int row) {
  if (rows_.empty()) return;
  selected_ = std::clamp(row, 0, row_count() - 1);
  lv_obj_scroll_to_view(boxes_[static_cast<std::size_t>(selected_)], LV_ANIM_OFF);
  paint();
}

void SettingsScreen::paint() {
  const Palette& p = palette(mode_);
  const lv_color_t white = lv_color_hex(0xFFFFFF);
  lv_obj_set_style_bg_color(root_, p.bg, 0);
  lv_obj_set_style_text_color(back_icon_, p.text_muted, 0);
  lv_obj_set_style_text_color(title_, p.text, 0);
  lv_obj_set_style_text_color(hint_, p.text_muted, 0);
  for (std::size_t i = 0; i < boxes_.size(); ++i) {
    const bool on = static_cast<int>(i) == selected_;
    lv_obj_set_style_bg_color(boxes_[i], on ? p.accent : p.surface, 0);
    lv_obj_set_style_text_color(icons_[i], on ? white : p.accent, 0);
    lv_obj_set_style_text_color(labels_[i], on ? white : p.text, 0);
    lv_obj_set_style_text_color(values_[i], on ? white : p.text_muted, 0);
  }
}

void SettingsScreen::on_clicked(lv_event_t* e) {
  auto* self = static_cast<SettingsScreen*>(lv_event_get_user_data(e));
  const auto* target = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
  int tapped = kBack;
  for (std::size_t i = 0; i < self->boxes_.size(); ++i) {
    if (self->boxes_[i] == target) tapped = static_cast<int>(i);
  }
  if (tapped != kBack) self->select(tapped);
  self->tapped_ = tapped;
  // The handler may close this screen, which must not happen inside LVGL's own event.
  if (self->on_tap_ && !self->tap_queued_) {
    self->tap_queued_ = true;
    lv_async_call(run_tap, self);
  }
}

void SettingsScreen::run_tap(void* p) {
  auto* self = static_cast<SettingsScreen*>(p);
  self->tap_queued_ = false;
  if (self->on_tap_) {
    const std::function<void(int)> f = self->on_tap_;  // the call may delete this screen
    f(self->tapped_);
  }
}

}  // namespace hog
