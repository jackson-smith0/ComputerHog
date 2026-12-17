#include "ui/route_detail_screen.hpp"

#include <algorithm>

#include "ui/fonts/fonts.hpp"
#include "ui/route_list_screen.hpp"

namespace hog {
namespace {

constexpr int kScreenW = 240;
constexpr int kScreenH = 320;
constexpr int kMargin = 8;
constexpr int kPreviewTop = 64;
constexpr int kPreviewH = 96;
constexpr int kStatTop = 166;
constexpr int kStatH = 40;
constexpr int kStatGap = 4;
constexpr int kProfileTop = 212;
constexpr int kProfileH = 30;
constexpr int kButtonTop = 250;
constexpr int kButtonH = 38;
constexpr int kDeleteW = 74;
constexpr int kDot = 10;

lv_obj_t* make_label(lv_obj_t* parent, const lv_font_t* font, const char* text) {
  lv_obj_t* l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, 0);
  lv_label_set_text(l, text);
  return l;
}

lv_obj_t* make_box(lv_obj_t* parent) {
  lv_obj_t* o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_set_scrollable(o, false);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
  return o;
}

lv_obj_t* make_dot(lv_obj_t* parent, lv_point_precise_t at) {
  lv_obj_t* o = make_box(parent);
  lv_obj_set_size(o, kDot, kDot);
  lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_border_width(o, 2, 0);
  lv_obj_set_pos(o, static_cast<int>(at.x) - kDot / 2, static_cast<int>(at.y) - kDot / 2);
  lv_obj_set_clickable(o, false);
  return o;
}

}  // namespace

RouteDetailScreen::RouteDetailScreen(RouteDetail detail, ThemeMode mode, const LocalTime* local)
    : d_(std::move(detail)), mode_(mode), local_(local) {
  root_ = lv_obj_create(nullptr);
  lv_obj_remove_style_all(root_);
  lv_obj_set_scrollable(root_, false);
  lv_obj_set_size(root_, kScreenW, kScreenH);
  lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, 0);
  status_ = std::make_unique<StatusBar>(root_);

  back_ = lv_obj_create(root_);
  lv_obj_remove_style_all(back_);
  lv_obj_set_scrollable(back_, false);
  lv_obj_set_pos(back_, 0, 22);
  lv_obj_set_size(back_, kScreenW, 40);
  lv_obj_set_clickable(back_, true);
  lv_obj_add_event_cb(back_, on_clicked, LV_EVENT_CLICKED, this);
  back_icon_ = make_label(back_, &lv_font_montserrat_14, LV_SYMBOL_LEFT);
  lv_obj_align(back_icon_, LV_ALIGN_LEFT_MID, 14, 0);
  title_ = make_label(back_, &hog_text_18, d_.name.c_str());
  lv_label_set_long_mode(title_, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_width(title_, kScreenW - 34 - 12);
  lv_obj_align(title_, LV_ALIGN_LEFT_MID, 34, 0);

  // The route and, when the rider is near, the rider: fitted together so both show.
  const int pw = kScreenW - 2 * kMargin;
  preview_ = make_box(root_);
  lv_obj_set_pos(preview_, kMargin, kPreviewTop);
  lv_obj_set_size(preview_, pw, kPreviewH);
  lv_obj_set_style_radius(preview_, 10, 0);
  lv_obj_set_style_clip_corner(preview_, true, 0);
  std::vector<LatLon> all = d_.line;
  if (d_.you && !d_.line.empty()) all.push_back(*d_.you);
  std::vector<lv_point_precise_t> fitted = fit_outline(all, pw, kPreviewH, 12);
  const bool with_you = d_.you && !d_.line.empty() && fitted.size() == all.size();
  if (with_you) {
    lead_pts_ = {fitted.back(), fitted.front()};
    fitted.pop_back();
  }
  route_pts_ = std::move(fitted);
  if (with_you) {
    lead_line_ = lv_line_create(preview_);
    lv_obj_set_style_line_width(lead_line_, 2, 0);
    lv_obj_set_style_line_dash_width(lead_line_, 5, 0);
    lv_obj_set_style_line_dash_gap(lead_line_, 4, 0);
    lv_line_set_points(lead_line_, lead_pts_.data(), 2);
  }
  route_line_ = lv_line_create(preview_);
  lv_obj_set_style_line_width(route_line_, 3, 0);
  lv_obj_set_style_line_rounded(route_line_, true, 0);
  lv_line_set_points(route_line_, route_pts_.data(), static_cast<uint32_t>(route_pts_.size()));
  if (!route_pts_.empty()) start_dot_ = make_dot(preview_, route_pts_.front());
  if (with_you) you_dot_ = make_dot(preview_, lead_pts_[0]);

  const int sw = (pw - 2 * kStatGap) / 3;
  for (int i = 0; i < 3; ++i) {
    lv_obj_t* b = make_box(root_);
    lv_obj_set_pos(b, kMargin + i * (sw + kStatGap), kStatTop);
    lv_obj_set_size(b, sw, kStatH);
    lv_obj_set_style_radius(b, 8, 0);
    stat_box_[i] = b;
    stat_value_[i] = make_label(b, &hog_text_18, d_.stats[i].value.c_str());
    lv_obj_align(stat_value_[i], LV_ALIGN_TOP_MID, 0, 2);
    stat_unit_[i] = make_label(b, &hog_text_12, d_.stats[i].unit.c_str());
    lv_obj_align(stat_unit_[i], LV_ALIGN_BOTTOM_MID, 0, -3);
  }

  profile_ = std::make_unique<ProfileChart>(root_);
  lv_obj_set_pos(profile_->obj(), kMargin, kProfileTop);
  lv_obj_set_size(profile_->obj(), pw, kProfileH);
  no_profile_ = make_label(root_, &hog_text_12, d_.no_profile.c_str());
  lv_obj_set_pos(no_profile_, 0, kProfileTop + 8);
  lv_obj_set_width(no_profile_, kScreenW);
  lv_obj_set_style_text_align(no_profile_, LV_TEXT_ALIGN_CENTER, 0);
  const bool has_profile = !d_.heights.empty();
  lv_obj_set_hidden(profile_->obj(), !has_profile);
  lv_obj_set_hidden(no_profile_, has_profile);

  const int primary_w = pw - kDeleteW - 6;
  for (int i = 0; i < 2; ++i) {
    lv_obj_t* b = make_box(root_);
    lv_obj_set_pos(b, i == 0 ? kMargin : kMargin + primary_w + 6, kButtonTop);
    lv_obj_set_size(b, i == 0 ? primary_w : kDeleteW, kButtonH);
    lv_obj_set_style_radius(b, 10, 0);
    lv_obj_set_clickable(b, true);
    lv_obj_add_event_cb(b, on_clicked, LV_EVENT_CLICKED, this);
    button_[i] = b;
    button_label_[i] = make_label(b, &hog_text_14, i == 0 ? d_.primary.c_str() : "Delete");
    lv_obj_center(button_label_[i]);
  }

  hint_ = make_label(root_, &hog_text_12, "Lap moves    Start chooses");
  lv_obj_align(hint_, LV_ALIGN_BOTTOM_MID, 0, -12);
  paint();
}

RouteDetailScreen::~RouteDetailScreen() {
  if (tap_queued_) lv_async_call_cancel(run_tap, this);
  status_.reset();
  profile_.reset();
  if (root_ != nullptr) lv_obj_delete(root_);
}

void RouteDetailScreen::update(const RideSnapshot& s) { status_->set(s, *local_, palette(mode_)); }

void RouteDetailScreen::next() { select(selected_ == kPrimary ? kDelete : kPrimary); }

void RouteDetailScreen::select(int button) {
  selected_ = std::clamp(button, kPrimary, kDelete);
  paint();
}

void RouteDetailScreen::paint() {
  const Palette& p = palette(mode_);
  const lv_color_t white = lv_color_hex(0xFFFFFF);
  lv_obj_set_style_bg_color(root_, p.bg, 0);
  lv_obj_set_style_text_color(back_icon_, p.text_muted, 0);
  lv_obj_set_style_text_color(title_, p.text, 0);
  lv_obj_set_style_bg_color(preview_, p.surface, 0);
  lv_obj_set_style_line_color(route_line_, p.accent, 0);
  if (lead_line_ != nullptr) lv_obj_set_style_line_color(lead_line_, p.text_muted, 0);
  if (start_dot_ != nullptr) {
    lv_obj_set_style_bg_color(start_dot_, kSuccessColor, 0);
    lv_obj_set_style_border_color(start_dot_, p.surface, 0);
  }
  if (you_dot_ != nullptr) {
    lv_obj_set_style_bg_color(you_dot_, p.text, 0);
    lv_obj_set_style_border_color(you_dot_, p.surface, 0);
  }
  for (int i = 0; i < 3; ++i) {
    lv_obj_set_style_bg_color(stat_box_[i], p.surface, 0);
    lv_obj_set_style_text_color(stat_value_[i], p.text, 0);
    lv_obj_set_style_text_color(stat_unit_[i], p.text_muted, 0);
  }
  profile_->set(d_.heights, d_.colors, std::nullopt, p.text);
  lv_obj_set_style_text_color(no_profile_, p.text_muted, 0);
  for (int i = 0; i < 2; ++i) {
    const bool on = i == selected_;
    const lv_color_t fill = i == kDelete ? p.alert : p.accent;
    lv_obj_set_style_bg_color(button_[i], on ? fill : p.surface, 0);
    lv_obj_set_style_border_width(button_[i], on ? 0 : 2, 0);
    lv_obj_set_style_border_color(button_[i], fill, 0);
    lv_obj_set_style_text_color(button_label_[i], on ? white : i == kDelete ? p.alert : p.text, 0);
  }
  lv_obj_set_style_text_color(hint_, p.text_muted, 0);
}

void RouteDetailScreen::on_clicked(lv_event_t* e) {
  auto* self = static_cast<RouteDetailScreen*>(lv_event_get_user_data(e));
  const auto* target = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
  int tapped = kBack;
  for (int i = 0; i < 2; ++i) {
    if (self->button_[i] == target) tapped = i;
  }
  if (tapped != kBack) self->select(tapped);
  self->tapped_ = tapped;
  if (self->on_tap_ && !self->tap_queued_) {
    self->tap_queued_ = true;
    lv_async_call(run_tap, self);
  }
}

void RouteDetailScreen::run_tap(void* p) {
  auto* self = static_cast<RouteDetailScreen*>(p);
  self->tap_queued_ = false;
  if (self->on_tap_) {
    const std::function<void(int)> f = self->on_tap_;  // the call may delete this screen
    f(self->tapped_);
  }
}

}  // namespace hog
