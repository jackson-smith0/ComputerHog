#include "ui/choice_screen.hpp"

#include <algorithm>

#include "ui/fonts/fonts.hpp"

namespace hog {
namespace {

constexpr int kScreenW = 240;
constexpr int kOptionH = 50;
constexpr int kOptionGap = 10;
constexpr int kMargin = 12;

}  // namespace

ChoiceScreen::ChoiceScreen(const std::string& title, const std::string& subtitle,
                           std::vector<std::string> options, int alert_option, ThemeMode mode)
    : mode_(mode), alert_option_(alert_option) {
  const Palette& p = palette(mode_);
  root_ = lv_obj_create(nullptr);
  lv_obj_remove_style_all(root_);
  lv_obj_set_scrollable(root_, false);
  lv_obj_set_size(root_, kScreenW, 320);
  lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(root_, p.bg, 0);

  lv_obj_t* t = lv_label_create(root_);
  lv_obj_set_style_text_font(t, &hog_text_18, 0);
  lv_obj_set_style_text_color(t, p.text, 0);
  lv_label_set_text(t, title.c_str());
  lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 34);

  lv_obj_t* s = lv_label_create(root_);
  lv_obj_set_style_text_font(s, &hog_text_14, 0);
  lv_obj_set_style_text_color(s, p.text_muted, 0);
  lv_label_set_text(s, subtitle.c_str());
  lv_obj_align(s, LV_ALIGN_TOP_MID, 0, 62);

  const int top = 104;
  for (std::size_t i = 0; i < options.size(); ++i) {
    lv_obj_t* box = lv_obj_create(root_);
    lv_obj_remove_style_all(box);
    lv_obj_set_scrollable(box, false);
    lv_obj_set_size(box, kScreenW - 2 * kMargin, kOptionH);
    lv_obj_set_pos(box, kMargin, top + static_cast<int>(i) * (kOptionH + kOptionGap));
    lv_obj_set_style_radius(box, 12, 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_t* label = lv_label_create(box);
    lv_obj_set_style_text_font(label, &hog_text_18, 0);
    lv_label_set_text(label, options[i].c_str());
    lv_obj_center(label);
    boxes_.push_back(box);
    labels_.push_back(label);
  }

  lv_obj_t* hint = lv_label_create(root_);
  lv_obj_set_style_text_font(hint, &hog_text_12, 0);
  lv_obj_set_style_text_color(hint, p.text_muted, 0);
  lv_label_set_text(hint, "Power and Lap move    Start chooses");
  lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, -12);
  paint();
}

ChoiceScreen::~ChoiceScreen() {
  if (root_ != nullptr) lv_obj_delete(root_);
}

void ChoiceScreen::move(int delta) {
  if (boxes_.empty()) return;
  selected_ = std::clamp(selected_ + delta, 0, static_cast<int>(boxes_.size()) - 1);
  paint();
}

void ChoiceScreen::paint() {
  const Palette& p = palette(mode_);
  for (std::size_t i = 0; i < boxes_.size(); ++i) {
    const bool on = static_cast<int>(i) == selected_;
    const lv_color_t fill = static_cast<int>(i) == alert_option_ ? p.alert : p.accent;
    lv_obj_set_style_bg_color(boxes_[i], on ? fill : p.surface, 0);
    lv_obj_set_style_text_color(labels_[i], on ? lv_color_hex(0xFFFFFF) : p.text, 0);
  }
}

}  // namespace hog
