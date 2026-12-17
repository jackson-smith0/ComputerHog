#include "ui/nav_banner.hpp"

#include "core/ride/fields.hpp"
#include "ui/fonts/fonts.hpp"

namespace hog {
namespace {

constexpr int kHeight = 88;
constexpr int kIcon = 56;
constexpr int kThenIcon = 24;
const lv_color_t kInk = lv_color_hex(0xFFFFFF);

}  // namespace

const char* cue_word(CueKind kind) {
  switch (kind) {
    case CueKind::kLeft: return "LEFT";
    case CueKind::kRight: return "RIGHT";
    case CueKind::kSlightLeft: return "SLIGHT LEFT";
    case CueKind::kSlightRight: return "SLIGHT RIGHT";
    case CueKind::kSharpLeft: return "SHARP LEFT";
    case CueKind::kSharpRight: return "SHARP RIGHT";
    case CueKind::kUTurn: return "U-TURN";
    case CueKind::kStraight: return "STRAIGHT";
    case CueKind::kSummit: return "SUMMIT";
    case CueKind::kFood: return "FOOD";
    case CueKind::kWater: return "WATER";
    case CueKind::kDanger: return "DANGER";
    case CueKind::kGeneric: return "NOTE";
    case CueKind::kFinish: return "FINISH";
  }
  return "";
}

NavBanner::NavBanner(lv_obj_t* parent, int x, int y, int w) {
  root_ = lv_obj_create(parent);
  lv_obj_remove_style_all(root_);
  lv_obj_set_scrollable(root_, false);
  lv_obj_set_clickable(root_, false);  // swipes over it reach the page under it
  lv_obj_set_pos(root_, x, y);
  lv_obj_set_size(root_, w, kHeight);
  lv_obj_set_style_radius(root_, 14, 0);
  lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, 0);
  lv_obj_set_style_shadow_width(root_, 16, 0);
  lv_obj_set_style_shadow_opa(root_, LV_OPA_40, 0);

  icon_ = std::make_unique<CueIcon>(root_, kIcon);
  lv_obj_align(icon_->root(), LV_ALIGN_LEFT_MID, 12, 0);

  const int text_x = 12 + kIcon + 12;
  label_ = lv_label_create(root_);
  lv_obj_set_style_text_font(label_, &hog_text_18, 0);
  lv_obj_set_style_text_color(label_, kInk, 0);
  // One line only: a long cue note ends in dots instead of running into the distance.
  lv_label_set_long_mode(label_, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_size(label_, w - text_x - 8, lv_font_get_line_height(&hog_text_18));
  lv_obj_set_pos(label_, text_x, 10);

  value_ = lv_label_create(root_);
  lv_obj_set_style_text_font(value_, &hog_num_44, 0);
  lv_obj_set_style_text_color(value_, kInk, 0);
  lv_obj_set_pos(value_, text_x, 32);

  unit_ = lv_label_create(root_);
  lv_obj_set_style_text_font(unit_, &hog_text_18, 0);
  lv_obj_set_style_text_color(unit_, kInk, 0);
  lv_obj_align_to(unit_, value_, LV_ALIGN_OUT_RIGHT_BOTTOM, 4, -6);

  then_ = lv_label_create(root_);
  lv_obj_set_style_text_font(then_, &hog_text_14, 0);
  lv_obj_set_style_text_color(then_, kInk, 0);
  lv_label_set_text(then_, "then");
  lv_obj_align(then_, LV_ALIGN_BOTTOM_RIGHT, -12 - kThenIcon - 4, -14);
  then_icon_ = std::make_unique<CueIcon>(root_, kThenIcon);
  lv_obj_align(then_icon_->root(), LV_ALIGN_BOTTOM_RIGHT, -10, -10);

  lv_obj_set_hidden(root_, true);
}

bool NavBanner::visible() const { return !lv_obj_is_hidden(root_); }

void NavBanner::show(const NavPrompt& p, Units units, const Palette& palette, bool turns) {
  if (p.alert == NavAlert::kNone || (p.alert == NavAlert::kTurn && !turns)) {
    lv_obj_set_hidden(root_, true);
    text_.clear();
    return;
  }

  lv_color_t bg = palette.accent;
  std::string label;
  std::string value;
  std::string unit;
  bool then = false;
  switch (p.alert) {
    case NavAlert::kTurn: {
      label = p.note.empty() ? cue_word(p.kind) : p.note;
      const FormattedField d = format_short_distance(p.distance_m, units);
      value = d.value;
      unit = d.unit;
      icon_->set_kind(p.kind, kInk);
      if (p.then_kind) {
        then_icon_->set_kind(*p.then_kind, kInk);
        then = true;
      }
      break;
    }
    case NavAlert::kOffCourse: {
      bg = palette.alert;
      label = "OFF COURSE";
      const FormattedField d = format_short_distance(p.distance_m, units);
      value = d.value;
      unit = d.unit;
      icon_->set_pointer(p.pointer_deg, kInk);
      break;
    }
    case NavAlert::kLeadIn: {
      label = p.note;
      if (p.distance_m >= 0) {
        const FormattedField d = format_short_distance(p.distance_m, units);
        value = d.value;
        unit = d.unit;
      }
      icon_->set_pointer(p.pointer_deg, kInk);
      break;
    }
    case NavAlert::kWrongWay:
      bg = palette.alert;
      label = "WRONG WAY";
      icon_->set_kind(CueKind::kUTurn, kInk);
      break;
    case NavAlert::kBackOnCourse:
      bg = kSuccessColor;
      label = "BACK ON COURSE";
      icon_->set_kind(CueKind::kStraight, kInk);
      break;
    case NavAlert::kFinished:
      label = "FINISH";
      icon_->set_kind(CueKind::kFinish, kInk);
      break;
    case NavAlert::kNone:
      break;
  }

  lv_obj_set_style_bg_color(root_, bg, 0);
  lv_label_set_text(label_, label.c_str());
  lv_label_set_text(value_, value.c_str());
  lv_label_set_text(unit_, unit.c_str());
  lv_obj_set_hidden(value_, value.empty());
  lv_obj_set_hidden(unit_, value.empty());
  // Without a distance the words sit in the middle of the banner, larger.
  if (value.empty()) {
    lv_obj_align(label_, LV_ALIGN_LEFT_MID, 12 + kIcon + 12, 0);
  } else {
    lv_obj_set_pos(label_, 12 + kIcon + 12, 10);
    lv_obj_align_to(unit_, value_, LV_ALIGN_OUT_RIGHT_BOTTOM, 4, -6);
  }
  lv_obj_set_hidden(then_, !then);
  lv_obj_set_hidden(then_icon_->root(), !then);
  lv_obj_set_hidden(root_, false);

  text_ = label;
  if (p.alert == NavAlert::kTurn) text_ = cue_word(p.kind);
  if (!value.empty()) text_ += " " + value + " " + unit;
  if (then) text_ += std::string(" then ") + cue_word(*p.then_kind);
}

}  // namespace hog
