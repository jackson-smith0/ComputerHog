#include "ui/time_edit_screen.hpp"

#include <cstdio>

#include "core/util/local_time.hpp"
#include "core/util/time.hpp"
#include "ui/fonts/fonts.hpp"

namespace hog {
namespace {

constexpr int kScreenW = 240;
constexpr int kScreenH = 320;
constexpr int kMargin = 12;
constexpr int kRowTop = 58;
constexpr int kRowH = 36;
constexpr int kRowGap = 4;
constexpr int kStepW = 44;
constexpr int kMinYear = 2024;
constexpr int kMaxYear = 2099;

constexpr const char* kNames[] = {"Day", "Month", "Year", "Hour", "Minute"};
constexpr const char* kMonths[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                   "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};

int days_in_month(int year, int month) {
  static constexpr int kDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  const bool leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
  return month == 2 && leap ? 29 : kDays[month - 1];
}

lv_obj_t* make_box(lv_obj_t* parent, int x, int y, int w, int h, lv_event_cb_t cb, void* user) {
  lv_obj_t* box = lv_obj_create(parent);
  lv_obj_remove_style_all(box);
  lv_obj_set_scrollable(box, false);
  lv_obj_set_pos(box, x, y);
  lv_obj_set_size(box, w, h);
  lv_obj_set_style_radius(box, 10, 0);
  lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
  if (cb != nullptr) {
    lv_obj_set_clickable(box, true);
    lv_obj_add_event_cb(box, cb, LV_EVENT_CLICKED, user);
  } else {
    lv_obj_set_clickable(box, false);
  }
  return box;
}

lv_obj_t* make_label(lv_obj_t* parent, const lv_font_t* font, const char* text) {
  lv_obj_t* l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, 0);
  lv_label_set_text(l, text);
  return l;
}

}  // namespace

TimeEditScreen::TimeEditScreen(std::int64_t local_s, bool clock_24h, ThemeMode mode)
    : mode_(mode), clock_24h_(clock_24h) {
  const CivilTime c = civil_from_unix(local_s);
  values_ = {c.day, c.month, c.year < kMinYear ? kMinYear : (c.year > kMaxYear ? kMaxYear : c.year),
             c.hour, c.minute};

  root_ = lv_obj_create(nullptr);
  lv_obj_remove_style_all(root_);
  lv_obj_set_scrollable(root_, false);
  lv_obj_set_size(root_, kScreenW, kScreenH);
  lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, 0);

  lv_obj_t* title = make_label(root_, &hog_text_18, "Set date and time");
  lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 8);
  lv_obj_set_style_text_color(title, palette(mode_).text, 0);
  summary_ = make_label(root_, &hog_text_14, "");
  lv_obj_align(summary_, LV_ALIGN_TOP_MID, 0, 34);

  const int row_w = kScreenW - 2 * kMargin;
  for (int i = 0; i < kFieldCount; ++i) {
    const auto k = static_cast<std::size_t>(i);
    const int y = kRowTop + i * (kRowH + kRowGap);
    rows_[k] = make_box(root_, kMargin, y, row_w, kRowH, nullptr, nullptr);
    labels_[k] = make_label(rows_[k], &hog_text_14, kNames[i]);
    lv_obj_align(labels_[k], LV_ALIGN_LEFT_MID, 10, 0);
    // The steppers are on the screen, not in the row, so each is its own large target.
    minus_[k] = make_box(root_, kMargin + 64, y, kStepW, kRowH, on_clicked, this);
    lv_obj_center(make_label(minus_[k], &lv_font_montserrat_14, LV_SYMBOL_MINUS));
    plus_[k] = make_box(root_, kMargin + row_w - kStepW, y, kStepW, kRowH, on_clicked, this);
    lv_obj_center(make_label(plus_[k], &lv_font_montserrat_14, LV_SYMBOL_PLUS));
    value_labels_[k] = make_label(root_, &hog_text_18, "");
    lv_obj_set_width(value_labels_[k], row_w - 64 - 2 * kStepW);
    lv_obj_set_style_text_align(value_labels_[k], LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(value_labels_[k], kMargin + 64 + kStepW, y + (kRowH - 22) / 2);
  }
  const int buttons_y = kRowTop + kFieldCount * (kRowH + kRowGap) + 4;
  const int half = (row_w - 8) / 2;
  cancel_ = make_box(root_, kMargin, buttons_y, half, 40, on_clicked, this);
  cancel_label_ = make_label(cancel_, &hog_text_18, "Cancel");
  lv_obj_center(cancel_label_);
  save_ = make_box(root_, kMargin + half + 8, buttons_y, half, 40, on_clicked, this);
  save_label_ = make_label(save_, &hog_text_18, "Save");
  lv_obj_center(save_label_);

  hint_ = make_label(root_, &hog_text_12, "Tap - or +    Lap moves    Start adds");
  lv_obj_align(hint_, LV_ALIGN_BOTTOM_MID, 0, -6);
  show_values();
  paint();
}

TimeEditScreen::~TimeEditScreen() {
  if (done_queued_) lv_async_call_cancel(run_done, this);
  if (root_ != nullptr) lv_obj_delete(root_);
}

void TimeEditScreen::step(int field, int delta) {
  int& v = values_[static_cast<std::size_t>(field)];
  auto wrap = [&](int lo, int hi) { v = lo + ((v - lo + delta) % (hi - lo + 1) + (hi - lo + 1)) % (hi - lo + 1); };
  switch (field) {
    case kDay: wrap(1, days_in_month(values_[kYear], values_[kMonth])); break;
    case kMonth: wrap(1, 12); break;
    case kYear: wrap(kMinYear, kMaxYear); break;
    case kHour: wrap(0, 23); break;
    case kMinute: wrap(0, 59); break;
    default: return;
  }
  // 31 Jan then February: the day comes down to the end of the month.
  const int last = days_in_month(values_[kYear], values_[kMonth]);
  if (values_[kDay] > last) values_[kDay] = last;
  show_values();
}

void TimeEditScreen::next_row() {
  selected_ = (selected_ + 1) % (kFieldCount + 1);
  paint();
}

std::int64_t TimeEditScreen::local_seconds() const {
  return unix_from_utc(values_[kYear], values_[kMonth], values_[kDay], values_[kHour],
                       values_[kMinute], 0);
}

void TimeEditScreen::show_values() {
  char buf[32];
  for (int i = 0; i < kFieldCount; ++i) {
    const int v = values_[static_cast<std::size_t>(i)];
    if (i == kMonth) {
      std::snprintf(buf, sizeof buf, "%s", kMonths[v - 1]);
    } else if (i == kHour && !clock_24h_) {
      std::snprintf(buf, sizeof buf, "%d %s", v % 12 == 0 ? 12 : v % 12, v < 12 ? "AM" : "PM");
    } else if (i == kMinute) {
      std::snprintf(buf, sizeof buf, "%02d", v);
    } else {
      std::snprintf(buf, sizeof buf, "%d", v);
    }
    lv_label_set_text(value_labels_[static_cast<std::size_t>(i)], buf);
  }
  LocalTime clock;
  clock.set_24h(clock_24h_);
  std::snprintf(buf, sizeof buf, "%d %s %d, ", values_[kDay], kMonths[values_[kMonth] - 1],
                values_[kYear]);
  lv_label_set_text(summary_, (buf + clock.clock(local_seconds())).c_str());
}

void TimeEditScreen::paint() {
  const Palette& p = palette(mode_);
  const lv_color_t white = lv_color_hex(0xFFFFFF);
  lv_obj_set_style_bg_color(root_, p.bg, 0);
  lv_obj_set_style_text_color(summary_, p.text_muted, 0);
  lv_obj_set_style_text_color(hint_, p.text_muted, 0);
  for (int i = 0; i < kFieldCount; ++i) {
    const auto k = static_cast<std::size_t>(i);
    const bool on = i == selected_;
    lv_obj_set_style_bg_color(rows_[k], on ? p.accent : p.surface, 0);
    lv_obj_set_style_text_color(labels_[k], on ? white : p.text_muted, 0);
    lv_obj_set_style_text_color(value_labels_[k], on ? white : p.text, 0);
    for (lv_obj_t* b : {minus_[k], plus_[k]}) {
      lv_obj_set_style_bg_color(b, on ? lv_color_darken(p.accent, 40) : p.divider, 0);
      lv_obj_set_style_text_color(lv_obj_get_child(b, 0), on ? white : p.text, 0);
    }
  }
  const bool save_on = selected_ == kSaveRow;
  lv_obj_set_style_bg_color(save_, save_on ? p.accent : p.surface, 0);
  lv_obj_set_style_text_color(save_label_, save_on ? white : p.accent, 0);
  lv_obj_set_style_bg_color(cancel_, p.surface, 0);
  lv_obj_set_style_text_color(cancel_label_, p.text, 0);
}

void TimeEditScreen::on_clicked(lv_event_t* e) {
  auto* self = static_cast<TimeEditScreen*>(lv_event_get_user_data(e));
  const auto* target = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
  for (int i = 0; i < kFieldCount; ++i) {
    const auto k = static_cast<std::size_t>(i);
    if (target == self->minus_[k] || target == self->plus_[k]) {
      self->selected_ = i;
      self->step(i, target == self->plus_[k] ? 1 : -1);
      self->paint();
      return;
    }
  }
  if (target != self->save_ && target != self->cancel_) return;
  self->done_saved_ = target == self->save_;
  // The handler closes this screen, which must not happen inside LVGL's own event.
  if (self->on_done_ && !self->done_queued_) {
    self->done_queued_ = true;
    lv_async_call(run_done, self);
  }
}

void TimeEditScreen::run_done(void* p) {
  auto* self = static_cast<TimeEditScreen*>(p);
  self->done_queued_ = false;
  if (self->on_done_) {
    const std::function<void(bool)> f = self->on_done_;  // the call deletes this screen
    f(self->done_saved_);
  }
}

}  // namespace hog
