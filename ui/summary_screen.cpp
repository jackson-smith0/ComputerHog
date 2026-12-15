#include "ui/summary_screen.hpp"

#include <algorithm>

#include <cstdio>

#include "core/ride/fields.hpp"
#include "ui/fonts/fonts.hpp"

namespace hog {
namespace {

constexpr int kScreenW = 240;
constexpr int kScreenH = 320;
constexpr int kHintH = 24;
constexpr int kMargin = 12;
constexpr int kColW = 108;
constexpr int kRowH = 42;
constexpr int kNoteH = 36;
constexpr int kLapRowH = 22;

lv_obj_t* text(lv_obj_t* parent, const lv_font_t* font, lv_color_t color, const std::string& s) {
  lv_obj_t* l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, color, 0);
  lv_label_set_text(l, s.c_str());
  return l;
}

// A label of fixed width with right-aligned text, for table columns.
lv_obj_t* cell(lv_obj_t* parent, const lv_font_t* font, lv_color_t color, const std::string& s, int x,
               int y, int w) {
  lv_obj_t* l = text(parent, font, color, s);
  lv_obj_set_width(l, w);
  lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_set_pos(l, x, y);
  return l;
}

std::string distance_text(double m, Units u) {
  const double d = u == Units::kMetric ? m / 1000.0 : m / 1609.344;
  char buf[24];
  std::snprintf(buf, sizeof buf, d < 100.0 ? "%.2f" : "%.1f", d);
  return buf;
}

}  // namespace

std::string format_ride_start(std::int64_t unix_s, int utc_offset_min) {
  static constexpr const char* kDays[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
  static constexpr const char* kMonths[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                            "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  const CivilTime c = civil_from_unix(unix_s + static_cast<std::int64_t>(utc_offset_min) * 60);
  char buf[48];
  std::snprintf(buf, sizeof buf, "%s %d %s %d, %02d:%02d", kDays[c.weekday], c.day,
                kMonths[c.month - 1], c.year, c.hour, c.minute);
  return buf;
}

SummaryScreen::SummaryScreen(const std::string& title, const std::string& subtitle,
                             const RideSnapshot& totals, const std::vector<LapSummary>& laps,
                             Units units, ThemeMode mode)
    : title_(title) {
  const Palette& p = palette(mode);
  root_ = lv_obj_create(nullptr);
  lv_obj_remove_style_all(root_);
  lv_obj_set_scrollable(root_, false);
  lv_obj_set_size(root_, kScreenW, kScreenH);
  lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(root_, p.bg, 0);

  content_ = lv_obj_create(root_);
  lv_obj_remove_style_all(content_);
  lv_obj_set_size(content_, kScreenW, kScreenH - kHintH - kNoteH);
  lv_obj_set_scrollbar_mode(content_, LV_SCROLLBAR_MODE_OFF);
  lv_obj_set_scroll_dir(content_, LV_DIR_VER);

  lv_obj_set_pos(text(content_, &hog_text_18, p.text, title), kMargin, 10);
  lv_obj_set_pos(text(content_, &hog_text_12, p.text_muted, subtitle), kMargin, 34);

  static constexpr FieldId kStats[] = {
      FieldId::kDistance,  FieldId::kMovingTime, FieldId::kAvgSpeed,       FieldId::kMaxSpeed,
      FieldId::kAscent,    FieldId::kKilojoules, FieldId::kAvgPower,       FieldId::kNormalizedPower,
      FieldId::kAvgHeartRate, FieldId::kMaxHeartRate};
  int y = 54;
  for (std::size_t i = 0; i < std::size(kStats); ++i) {
    const FormattedField f = format_field(kStats[i], totals, units);
    const int x = kMargin + static_cast<int>(i % 2) * (kColW + 4);
    const int row_y = y + static_cast<int>(i / 2) * kRowH;
    lv_obj_set_pos(text(content_, &hog_text_12, p.text_muted, f.label), x, row_y);
    lv_obj_t* v = text(content_, &hog_num_24, p.text, f.value);
    lv_obj_set_pos(v, x, row_y + 16);
    if (!f.unit.empty()) {
      lv_obj_t* u = text(content_, &hog_text_12, p.text_muted, f.unit);
      lv_obj_update_layout(v);
      lv_obj_set_pos(u, x + lv_obj_get_width(v) + 4, row_y + 26);
    }
  }
  y += 5 * kRowH + 8;

  lv_obj_t* rule = lv_obj_create(content_);
  lv_obj_remove_style_all(rule);
  lv_obj_set_size(rule, kScreenW - 2 * kMargin, 1);
  lv_obj_set_pos(rule, kMargin, y);
  lv_obj_set_style_bg_opa(rule, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(rule, p.divider, 0);
  y += 10;

  const char* dist_unit = units == Units::kMetric ? "KM" : "MI";
  lv_obj_set_pos(text(content_, &hog_text_12, p.text_muted, "LAP"), kMargin, y);
  cell(content_, &hog_text_12, p.text_muted, "TIME", 52, y, 60);
  cell(content_, &hog_text_12, p.text_muted, dist_unit, 112, y, 56);
  cell(content_, &hog_text_12, p.text_muted, "AVG W", 168, y, 60);
  y += 18;
  // Four labels a lap: a long interval session must not run the 256 KB LVGL heap out, so only
  // the first laps are listed. Every lap is in the saved FIT file.
  const std::size_t shown = std::min(laps.size(), kMaxLapRows);
  for (std::size_t i = 0; i < shown; ++i) {
    const LapSummary& l = laps[i];
    lv_obj_set_pos(text(content_, &hog_text_14, p.text, std::to_string(l.index + 1)), kMargin, y);
    cell(content_, &hog_text_14, p.text, format_duration(l.timer_ms), 52, y, 60);
    cell(content_, &hog_text_14, p.text, distance_text(l.distance_m, units), 112, y, 56);
    cell(content_, &hog_text_14, p.text, l.avg_power ? std::to_string(*l.avg_power) : "--", 168, y, 60);
    y += kLapRowH;
  }
  if (laps.size() > shown) {
    const std::string more = "and " + std::to_string(laps.size() - shown) + " more laps in the ride file";
    lv_obj_set_pos(text(content_, &hog_text_12, p.text_muted, more), kMargin, y + 2);
    y += kLapRowH;
  }
  // Bottom padding so the last lap can scroll clear of the hint bar.
  lv_obj_t* pad = lv_obj_create(content_);
  lv_obj_remove_style_all(pad);
  lv_obj_set_size(pad, 1, 12);
  lv_obj_set_pos(pad, 0, y);

  lv_obj_t* hint_bar = lv_obj_create(root_);
  lv_obj_remove_style_all(hint_bar);
  lv_obj_set_size(hint_bar, kScreenW, kHintH);
  lv_obj_set_pos(hint_bar, 0, kScreenH - kHintH);
  lv_obj_set_style_bg_opa(hint_bar, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(hint_bar, p.surface, 0);
  lv_obj_t* hint = text(hint_bar, &hog_text_12, p.text_muted, "Lap scrolls    Start: done");
  lv_obj_center(hint);

  lv_obj_t* note_bar = lv_obj_create(root_);
  lv_obj_remove_style_all(note_bar);
  lv_obj_set_size(note_bar, kScreenW, kNoteH);
  lv_obj_set_pos(note_bar, 0, kScreenH - kHintH - kNoteH);
  lv_obj_set_style_bg_opa(note_bar, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(note_bar, p.bg, 0);
  lv_obj_set_style_border_side(note_bar, LV_BORDER_SIDE_TOP, 0);
  lv_obj_set_style_border_width(note_bar, 1, 0);
  lv_obj_set_style_border_color(note_bar, p.divider, 0);
  note_ = text(note_bar, &hog_text_12, p.accent, kUploadNote);
  lv_obj_set_width(note_, kScreenW - 2 * kMargin);
  lv_label_set_long_mode(note_, LV_LABEL_LONG_MODE_WRAP);
  lv_obj_set_style_text_align(note_, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_center(note_);
}

void SummaryScreen::set_note(const std::string& note) {
  lv_label_set_text(note_, note.c_str());
}

std::string SummaryScreen::note() const { return lv_label_get_text(note_); }

SummaryScreen::~SummaryScreen() {
  if (root_ != nullptr) lv_obj_delete(root_);
}

void SummaryScreen::page_down() {
  if (lv_obj_get_scroll_bottom(content_) <= 0) {
    lv_obj_scroll_to_y(content_, 0, LV_ANIM_OFF);
  } else {
    scroll(1);
  }
}

void SummaryScreen::scroll(int direction) {
  lv_obj_scroll_by_bounded(content_, 0, -direction * (kScreenH - kHintH) / 2, LV_ANIM_OFF);
}

}  // namespace hog
