#include "ui/home_screen.hpp"

#include <cstdio>

#include "core/util/time.hpp"
#include "ui/fonts/fonts.hpp"
#include "ui/images/images.hpp"

namespace hog {
namespace {

constexpr int kScreenW = 240;
constexpr int kScreenH = 320;
constexpr int kMargin = 12;
constexpr int kRideTop = 80;
constexpr int kRideH = 100;
constexpr int kRoutesTop = 186;
constexpr int kSettingsTop = 238;
constexpr int kRowH = 46;
// The Routes icon: a bend from a green start dot, in a 16 x 18 box.
constexpr lv_point_precise_t kRouteIcon[] = {{3, 15}, {6, 11}, {12, 9}, {13, 5}, {9, 2}, {5, 3}};

lv_obj_t* make_box(lv_obj_t* parent, int y, int h, lv_event_cb_t cb, void* user) {
  lv_obj_t* box = lv_obj_create(parent);
  lv_obj_remove_style_all(box);
  lv_obj_set_scrollable(box, false);
  lv_obj_set_pos(box, kMargin, y);
  lv_obj_set_size(box, kScreenW - 2 * kMargin, h);
  lv_obj_set_style_radius(box, 14, 0);
  lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
  lv_obj_set_clickable(box, true);
  lv_obj_add_event_cb(box, cb, LV_EVENT_CLICKED, user);
  return box;
}

lv_obj_t* make_label(lv_obj_t* parent, const lv_font_t* font, const char* text) {
  lv_obj_t* l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, 0);
  lv_label_set_text(l, text);
  return l;
}

}  // namespace

std::string format_home_date(std::int64_t unix_s, const LocalTime& local) {
  static constexpr const char* kDays[] = {"Sunday",   "Monday", "Tuesday", "Wednesday",
                                          "Thursday", "Friday", "Saturday"};
  static constexpr const char* kMonths[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                            "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  const CivilTime c = civil_from_unix(local.to_local(unix_s));
  char buf[32];
  std::snprintf(buf, sizeof buf, "%s %d %s", kDays[c.weekday], c.day, kMonths[c.month - 1]);
  return buf;
}

HomeScreen::HomeScreen(ThemeMode mode, const LocalTime* local) : mode_(mode), local_(local) {
  root_ = lv_obj_create(nullptr);
  lv_obj_remove_style_all(root_);
  lv_obj_set_scrollable(root_, false);
  lv_obj_set_size(root_, kScreenW, kScreenH);
  lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, 0);
  status_ = std::make_unique<StatusBar>(root_);

  lv_obj_t* logo = lv_image_create(root_);
  lv_image_set_src(logo, &sir_loin_badge_40);
  lv_obj_set_pos(logo, 14, 28);

  // "Computer" in the text colour and "Hog" in orange, side by side.
  name_a_ = make_label(root_, &hog_text_18, "Computer");
  lv_obj_set_pos(name_a_, 62, 29);
  name_b_ = make_label(root_, &hog_text_18, "Hog");
  lv_obj_align_to(name_b_, name_a_, LV_ALIGN_OUT_RIGHT_MID, 1, 0);
  date_label_ = make_label(root_, &hog_text_12, "");
  lv_obj_set_pos(date_label_, 62, 51);

  ride_ = make_box(root_, kRideTop, kRideH, on_clicked, this);
  ride_icon_ = lv_image_create(ride_);
  lv_image_set_src(ride_icon_, &bike_icon_28);
  lv_obj_set_style_image_recolor_opa(ride_icon_, LV_OPA_COVER, 0);
  lv_obj_set_pos(ride_icon_, 16, 12);
  ride_label_ = make_label(ride_, &hog_text_18, "Ride");
  lv_obj_set_pos(ride_label_, 16, 46);
  ride_detail_ = make_label(ride_, &hog_text_12, "");
  lv_label_set_long_mode(ride_detail_, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_size(ride_detail_, kScreenW - 2 * kMargin - 32, lv_font_get_line_height(&hog_text_12));
  lv_obj_set_pos(ride_detail_, 16, 72);

  routes_ = make_box(root_, kRoutesTop, kRowH, on_clicked, this);
  routes_icon_ = lv_obj_create(routes_);
  lv_obj_remove_style_all(routes_icon_);
  lv_obj_set_size(routes_icon_, 16, 18);
  lv_obj_align(routes_icon_, LV_ALIGN_LEFT_MID, 15, 0);
  lv_obj_set_clickable(routes_icon_, false);
  routes_line_ = lv_line_create(routes_icon_);
  lv_line_set_points(routes_line_, kRouteIcon, sizeof kRouteIcon / sizeof kRouteIcon[0]);
  lv_obj_set_style_line_width(routes_line_, 3, 0);
  lv_obj_set_style_line_rounded(routes_line_, true, 0);
  routes_dot_ = lv_obj_create(routes_icon_);
  lv_obj_remove_style_all(routes_dot_);
  lv_obj_set_size(routes_dot_, 6, 6);
  lv_obj_set_pos(routes_dot_, 0, 12);
  lv_obj_set_style_radius(routes_dot_, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_opa(routes_dot_, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(routes_dot_, kSuccessColor, 0);
  routes_label_ = make_label(routes_, &hog_text_18, "Routes");
  lv_obj_align(routes_label_, LV_ALIGN_LEFT_MID, 42, 0);
  routes_arrow_ = make_label(routes_, &lv_font_montserrat_14, LV_SYMBOL_RIGHT);
  lv_obj_align(routes_arrow_, LV_ALIGN_RIGHT_MID, -16, 0);
  routes_value_label_ = make_label(routes_, &hog_text_14, "");
  lv_obj_align(routes_value_label_, LV_ALIGN_RIGHT_MID, -36, 0);

  settings_ = make_box(root_, kSettingsTop, kRowH, on_clicked, this);
  settings_icon_ = make_label(settings_, &lv_font_montserrat_14, LV_SYMBOL_SETTINGS);
  lv_obj_align(settings_icon_, LV_ALIGN_LEFT_MID, 16, 0);
  settings_label_ = make_label(settings_, &hog_text_18, "Settings");
  lv_obj_align(settings_label_, LV_ALIGN_LEFT_MID, 42, 0);
  settings_arrow_ = make_label(settings_, &lv_font_montserrat_14, LV_SYMBOL_RIGHT);
  lv_obj_align(settings_arrow_, LV_ALIGN_RIGHT_MID, -16, 0);

  hint_ = make_label(root_, &hog_text_12, "Tap, or Lap moves    Start chooses");
  lv_obj_align(hint_, LV_ALIGN_BOTTOM_MID, 0, -12);
  paint();
}

HomeScreen::~HomeScreen() {
  if (tap_queued_) lv_async_call_cancel(run_tap, this);
  status_.reset();
  if (root_ != nullptr) lv_obj_delete(root_);
}

void HomeScreen::set_theme(ThemeMode mode) {
  mode_ = mode;
  paint();
}

void HomeScreen::update(const RideSnapshot& s, const std::string& ride_detail) {
  status_->set(s, *local_, palette(mode_));
  const std::string date = s.utc_s ? format_home_date(*s.utc_s, *local_) : std::string();
  if (date != date_) {
    date_ = date;
    lv_label_set_text(date_label_, date_.c_str());
  }
  if (ride_detail != detail_) {
    detail_ = ride_detail;
    lv_label_set_text(ride_detail_, detail_.c_str());
  }
}

void HomeScreen::set_routes_value(const std::string& value) {
  if (value == routes_value_) return;
  routes_value_ = value;
  lv_label_set_text(routes_value_label_, routes_value_.c_str());
  lv_obj_align(routes_value_label_, LV_ALIGN_RIGHT_MID, -36, 0);
}

void HomeScreen::select(int option) {
  selected_ = option == kSettings ? kSettings : option == kRoutes ? kRoutes : kRide;
  paint();
}

void HomeScreen::paint() {
  const Palette& p = palette(mode_);
  const lv_color_t white = lv_color_hex(0xFFFFFF);
  lv_obj_set_style_bg_color(root_, p.bg, 0);
  lv_obj_set_style_text_color(name_a_, p.text, 0);
  lv_obj_set_style_text_color(name_b_, p.accent, 0);
  lv_obj_set_style_text_color(date_label_, p.text_muted, 0);
  lv_obj_set_style_text_color(hint_, p.text_muted, 0);

  const bool ride_on = selected_ == kRide;
  lv_obj_set_style_bg_color(ride_, ride_on ? p.accent : p.surface, 0);
  lv_obj_set_style_image_recolor(ride_icon_, ride_on ? white : p.accent, 0);
  lv_obj_set_style_text_color(ride_label_, ride_on ? white : p.text, 0);
  lv_obj_set_style_text_color(ride_detail_, ride_on ? white : p.text_muted, 0);

  const bool routes_on = selected_ == kRoutes;
  lv_obj_set_style_bg_color(routes_, routes_on ? p.accent : p.surface, 0);
  lv_obj_set_style_line_color(routes_line_, routes_on ? white : p.accent, 0);
  lv_obj_set_style_text_color(routes_label_, routes_on ? white : p.text, 0);
  lv_obj_set_style_text_color(routes_value_label_, routes_on ? white : p.text_muted, 0);
  lv_obj_set_style_text_color(routes_arrow_, routes_on ? white : p.text_muted, 0);

  const bool settings_on = selected_ == kSettings;
  lv_obj_set_style_bg_color(settings_, settings_on ? p.accent : p.surface, 0);
  for (lv_obj_t* l : {settings_icon_, settings_label_}) {
    lv_obj_set_style_text_color(l, settings_on ? white : p.text, 0);
  }
  lv_obj_set_style_text_color(settings_arrow_, settings_on ? white : p.text_muted, 0);
}

void HomeScreen::on_clicked(lv_event_t* e) {
  auto* self = static_cast<HomeScreen*>(lv_event_get_user_data(e));
  const auto* target = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
  self->select(target == self->settings_ ? kSettings : target == self->routes_ ? kRoutes : kRide);
  self->tapped_ = self->selected_;
  // The handler may close this screen, which must not happen inside LVGL's own event.
  if (self->on_tap_ && !self->tap_queued_) {
    self->tap_queued_ = true;
    lv_async_call(run_tap, self);
  }
}

void HomeScreen::run_tap(void* p) {
  auto* self = static_cast<HomeScreen*>(p);
  self->tap_queued_ = false;
  if (self->on_tap_ && self->tapped_ >= 0) {
    const std::function<void(int)> f = self->on_tap_;  // the call may delete this screen
    f(self->tapped_);
  }
}

}  // namespace hog
