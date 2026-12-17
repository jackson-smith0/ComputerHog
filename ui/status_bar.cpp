#include "ui/status_bar.hpp"

#include <cstdio>

#include "ui/fonts/fonts.hpp"

namespace hog {
namespace {

const char* battery_icon_for(std::optional<int> pct, bool charging) {
  if (charging) return LV_SYMBOL_CHARGE;
  if (!pct) return LV_SYMBOL_BATTERY_EMPTY;
  if (*pct >= 90) return LV_SYMBOL_BATTERY_FULL;
  if (*pct >= 60) return LV_SYMBOL_BATTERY_3;
  if (*pct >= 35) return LV_SYMBOL_BATTERY_2;
  if (*pct >= 10) return LV_SYMBOL_BATTERY_1;
  return LV_SYMBOL_BATTERY_EMPTY;
}

std::string clock_text(const RideSnapshot& s, const LocalTime& local) {
  if (!s.utc_s) return "--:--";
  return local.clock(*s.utc_s);
}

}  // namespace

StatusBar::StatusBar(lv_obj_t* parent) {
  bar_ = lv_obj_create(parent);
  lv_obj_remove_style_all(bar_);
  lv_obj_set_scrollable(bar_, false);
  lv_obj_set_size(bar_, LV_PCT(100), kStatusBarH);
  lv_obj_set_pos(bar_, 0, 0);
  lv_obj_set_style_bg_opa(bar_, LV_OPA_COVER, 0);
  // Touches pass through to the screen, which may watch for a swipe down from here.
  lv_obj_set_clickable(bar_, false);

  clock_ = lv_label_create(bar_);
  lv_obj_set_style_text_font(clock_, &hog_text_14, 0);
  lv_obj_align(clock_, LV_ALIGN_LEFT_MID, 8, 0);

  lv_obj_t* right = lv_obj_create(bar_);
  lv_obj_remove_style_all(right);
  lv_obj_set_scrollable(right, false);
  lv_obj_set_size(right, LV_SIZE_CONTENT, kStatusBarH);
  lv_obj_set_clickable(right, false);
  lv_obj_set_flex_flow(right, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(right, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(right, 6, 0);
  lv_obj_align(right, LV_ALIGN_RIGHT_MID, -8, 0);

  phone_ = lv_label_create(right);
  wifi_ = lv_label_create(right);
  gps_ = lv_label_create(right);
  ble_ = lv_label_create(right);
  battery_icon_ = lv_label_create(right);
  battery_pct_ = lv_label_create(right);
  for (lv_obj_t* l : {phone_, wifi_, gps_, ble_, battery_icon_}) {
    lv_obj_set_style_text_font(l, &lv_font_montserrat_14, 0);
  }
  lv_obj_set_style_text_font(battery_pct_, &hog_text_14, 0);
  lv_obj_set_style_pad_left(battery_pct_, 0, 0);
  lv_label_set_text(wifi_, LV_SYMBOL_WIFI);
  lv_obj_set_hidden(wifi_, true);
  lv_label_set_text(phone_, LV_SYMBOL_CALL);
  lv_obj_set_hidden(phone_, true);
  lv_label_set_text(gps_, LV_SYMBOL_GPS);
  lv_label_set_text(ble_, LV_SYMBOL_BLUETOOTH);
  lv_label_set_text(battery_icon_, "");
  lv_label_set_text(battery_pct_, "");
  lv_label_set_text(clock_, "");
}

void StatusBar::set(const RideSnapshot& s, const LocalTime& local, const Palette& p) {
  const std::string clock = clock_text(s, local);
  if (clock != last_clock_) {
    lv_label_set_text(clock_, clock.c_str());
    last_clock_ = clock;
  }
  const char* sym = battery_icon_for(s.battery_pct, s.charging);
  if (sym != last_battery_symbol_) {
    lv_label_set_text(battery_icon_, sym);
    last_battery_symbol_ = sym;
  }
  lv_obj_set_hidden(battery_icon_, !s.battery_pct.has_value() && !s.charging);
  const std::string pct = s.battery_pct ? std::to_string(*s.battery_pct) + "%" : "";
  if (pct != last_pct_) {
    lv_label_set_text(battery_pct_, pct.c_str());
    last_pct_ = pct;
  }
  const bool any_sensor =
      s.hr_connected || s.power_connected || s.speed_connected || s.cadence_connected;
  lv_obj_set_style_bg_color(bar_, p.bg, 0);
  lv_obj_set_style_text_color(clock_, p.text, 0);
  lv_obj_set_style_text_color(wifi_, p.accent, 0);
  lv_obj_set_style_text_color(phone_, p.accent, 0);
  lv_obj_set_style_text_color(gps_, s.gps_fix ? p.accent : p.text_muted, 0);
  lv_obj_set_style_text_color(ble_, any_sensor ? p.accent : p.text_muted, 0);
  const bool low = s.battery_pct && *s.battery_pct < 15 && !s.charging;
  lv_obj_set_style_text_color(battery_icon_, s.charging ? p.accent : low ? p.alert : p.text, 0);
  lv_obj_set_style_text_color(battery_pct_, low ? p.alert : p.text, 0);
}

void StatusBar::set_wifi(bool joined) {
  if (joined == wifi_shown_) return;
  wifi_shown_ = joined;
  lv_obj_set_hidden(wifi_, !joined);
}

void StatusBar::set_phone(bool connected) {
  if (connected == phone_shown_) return;
  phone_shown_ = connected;
  lv_obj_set_hidden(phone_, !connected);
}

}  // namespace hog
