#include "ui/choice_screen.hpp"

#include <algorithm>

#include "ui/fonts/fonts.hpp"

namespace hog {
namespace {

constexpr int kScreenW = 240;
constexpr int kOptionH = 50;
constexpr int kOptionWithDetailH = 58;
constexpr int kListTop = 104;
constexpr int kListBottom = 290;  // above the hint
constexpr int kOptionGap = 10;
constexpr int kMargin = 12;

std::vector<ChoiceOption> plain_options(std::vector<std::string> texts) {
  std::vector<ChoiceOption> out;
  for (std::string& t : texts) out.push_back({std::move(t), ""});
  return out;
}

}  // namespace

ChoiceScreen::ChoiceScreen(const std::string& title, const std::string& subtitle,
                           std::vector<std::string> options, int alert_option, ThemeMode mode)
    : ChoiceScreen(title, subtitle, plain_options(std::move(options)), alert_option, mode) {}

ChoiceScreen::ChoiceScreen(const std::string& title, const std::string& subtitle,
                           std::vector<ChoiceOption> options, int alert_option, ThemeMode mode,
                           const std::string& hint_text, int initial)
    : mode_(mode), alert_option_(alert_option), subtitle_(subtitle), options_(std::move(options)) {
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
  // A long subtitle (a route name) ends in dots instead of running off the screen.
  lv_point_t size;
  lv_text_get_size(&size, subtitle.c_str(), &hog_text_14, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
  if (size.x > kScreenW - 2 * kMargin) {
    lv_label_set_long_mode(s, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_size(s, kScreenW - 2 * kMargin, lv_font_get_line_height(&hog_text_14));
    lv_obj_set_style_text_align(s, LV_TEXT_ALIGN_CENTER, 0);
  }
  lv_obj_align(s, LV_ALIGN_TOP_MID, 0, 62);

  // The options scroll inside this box when there are more than fit.
  list_ = lv_obj_create(root_);
  lv_obj_remove_style_all(list_);
  lv_obj_set_pos(list_, 0, kListTop);
  lv_obj_set_size(list_, kScreenW, kListBottom - kListTop);
  lv_obj_set_scrollbar_mode(list_, LV_SCROLLBAR_MODE_OFF);
  lv_obj_set_scroll_dir(list_, LV_DIR_VER);

  bool any_detail = false;
  for (const ChoiceOption& o : options_) any_detail = any_detail || !o.detail.empty();
  const int option_h = any_detail ? kOptionWithDetailH : kOptionH;
  for (std::size_t i = 0; i < options_.size(); ++i) {
    lv_obj_t* box = lv_obj_create(list_);
    lv_obj_remove_style_all(box);
    lv_obj_set_scrollable(box, false);
    lv_obj_set_size(box, kScreenW - 2 * kMargin, option_h);
    lv_obj_set_pos(box, kMargin, static_cast<int>(i) * (option_h + kOptionGap));
    lv_obj_set_style_radius(box, 12, 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_clickable(box, true);
    lv_obj_set_scroll_on_focus(box, true);
    lv_obj_add_event_cb(box, on_clicked, LV_EVENT_CLICKED, this);
    lv_obj_t* label = lv_label_create(box);
    lv_obj_set_style_text_font(label, &hog_text_18, 0);
    lv_label_set_text(label, options_[i].text.c_str());
    lv_obj_t* detail = nullptr;
    if (options_[i].detail.empty()) {
      lv_obj_center(label);
    } else {
      lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
      lv_obj_set_size(label, kScreenW - 2 * kMargin - 28, lv_font_get_line_height(&hog_text_18));
      lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
      lv_obj_align(label, LV_ALIGN_TOP_MID, 0, 8);
      detail = lv_label_create(box);
      lv_obj_set_style_text_font(detail, &hog_text_12, 0);
      lv_label_set_text(detail, options_[i].detail.c_str());
      lv_obj_align(detail, LV_ALIGN_BOTTOM_MID, 0, -8);
    }
    boxes_.push_back(box);
    labels_.push_back(label);
    details_.push_back(detail);
  }

  lv_obj_t* hint = lv_label_create(root_);
  lv_obj_set_style_text_font(hint, &hog_text_12, 0);
  lv_obj_set_style_text_color(hint, p.text_muted, 0);
  lv_label_set_text(hint, hint_text.c_str());
  lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, -12);
  select(initial);
}

void ChoiceScreen::set_body(const std::string& big, const std::string& note) {
  const Palette& p = palette(mode_);
  body_ = big;
  int y = 62;
  if (!big.empty()) {
    lv_obj_t* b = lv_label_create(root_);
    lv_obj_set_style_text_font(b, &hog_num_44, 0);
    lv_obj_set_style_text_color(b, p.accent, 0);
    lv_label_set_text(b, big.c_str());
    lv_obj_align(b, LV_ALIGN_TOP_MID, 0, 84);
    y = 84 + lv_font_get_line_height(&hog_num_44) + 10;
  }
  int bottom = y;
  if (!note.empty()) {
    lv_obj_t* n = lv_label_create(root_);
    lv_obj_set_style_text_font(n, &hog_text_14, 0);
    lv_obj_set_style_text_color(n, p.text_muted, 0);
    lv_obj_set_style_text_align(n, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(n, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(n, kScreenW - 2 * kMargin);
    lv_label_set_text(n, note.c_str());
    lv_obj_align(n, LV_ALIGN_TOP_MID, 0, y);
    lv_point_t size;
    lv_text_get_size(&size, note.c_str(), &hog_text_14, 0, 0, kScreenW - 2 * kMargin, LV_TEXT_FLAG_NONE);
    bottom = y + size.y;
  }
  const int top = std::max(kListTop, bottom + 14);
  lv_obj_set_pos(list_, 0, top);
  lv_obj_set_size(list_, kScreenW, kListBottom - top);
}

ChoiceScreen::~ChoiceScreen() {
  if (tap_queued_) lv_async_call_cancel(run_tap, this);
  if (root_ != nullptr) lv_obj_delete(root_);
}

void ChoiceScreen::move(int delta) { select(selected_ + delta); }

void ChoiceScreen::next() {
  if (boxes_.empty()) return;
  select((selected_ + 1) % static_cast<int>(boxes_.size()));
}

void ChoiceScreen::on_clicked(lv_event_t* e) {
  auto* self = static_cast<ChoiceScreen*>(lv_event_get_user_data(e));
  const auto* target = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
  for (std::size_t i = 0; i < self->boxes_.size(); ++i) {
    if (self->boxes_[i] != target) continue;
    self->select(static_cast<int>(i));
    self->tapped_ = static_cast<int>(i);
    // The handler may close this screen, which must not happen inside LVGL's own event.
    if (self->on_tap_ && !self->tap_queued_) {
      self->tap_queued_ = true;
      lv_async_call(run_tap, self);
    }
    return;
  }
}

void ChoiceScreen::run_tap(void* p) {
  auto* self = static_cast<ChoiceScreen*>(p);
  self->tap_queued_ = false;
  if (self->on_tap_ && self->tapped_ >= 0) {
    // Copied first: the call may delete this screen and the function with it.
    const std::function<void(int)> f = self->on_tap_;
    f(self->tapped_);
  }
}

void ChoiceScreen::select(int i) {
  if (boxes_.empty()) return;
  selected_ = std::clamp(i, 0, static_cast<int>(boxes_.size()) - 1);
  lv_obj_scroll_to_view(boxes_[static_cast<std::size_t>(selected_)], LV_ANIM_OFF);
  paint();
}

void ChoiceScreen::paint() {
  const Palette& p = palette(mode_);
  for (std::size_t i = 0; i < boxes_.size(); ++i) {
    const bool on = static_cast<int>(i) == selected_;
    const lv_color_t fill = static_cast<int>(i) == alert_option_ ? p.alert : p.accent;
    lv_obj_set_style_bg_color(boxes_[i], on ? fill : p.surface, 0);
    lv_obj_set_style_text_color(labels_[i], on ? lv_color_hex(0xFFFFFF) : p.text, 0);
    if (details_[i] != nullptr) {
      lv_obj_set_style_text_color(details_[i], on ? lv_color_hex(0xFFFFFF) : p.text_muted, 0);
    }
  }
}

}  // namespace hog
