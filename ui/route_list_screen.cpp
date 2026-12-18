#include "ui/route_list_screen.hpp"

#include <algorithm>
#include <cmath>
#include <string>

#include "ui/fonts/fonts.hpp"

namespace hog {
namespace {

constexpr int kScreenW = 240;
constexpr int kScreenH = 320;
constexpr int kMargin = 8;
constexpr int kListTop = 80;
constexpr int kListBottom = 292;  // above the hint
constexpr int kRowH = 50;
constexpr int kRowGap = 5;
constexpr int kThumb = 34;

lv_obj_t* make_label(lv_obj_t* parent, const lv_font_t* font, const char* text) {
  lv_obj_t* l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, 0);
  lv_label_set_text(l, text);
  return l;
}

}  // namespace

std::vector<lv_point_precise_t> fit_outline(const std::vector<LatLon>& pts, int w, int h, int pad) {
  std::vector<lv_point_precise_t> out;
  if (pts.size() < 2) return out;
  const double k = std::cos(pts.front().lat_deg * M_PI / 180);
  double min_x = 1e300, max_x = -1e300, min_y = 1e300, max_y = -1e300;
  for (const LatLon& p : pts) {
    const double x = p.lon_deg * k, y = -p.lat_deg;
    min_x = std::min(min_x, x);
    max_x = std::max(max_x, x);
    min_y = std::min(min_y, y);
    max_y = std::max(max_y, y);
  }
  const double sx = (w - 2 * pad) / std::max(max_x - min_x, 1e-9);
  const double sy = (h - 2 * pad) / std::max(max_y - min_y, 1e-9);
  const double s = std::min(sx, sy);
  const double ox = (w - s * (max_x - min_x)) / 2, oy = (h - s * (max_y - min_y)) / 2;
  for (const LatLon& p : pts) {
    out.push_back({static_cast<lv_value_precise_t>(ox + (p.lon_deg * k - min_x) * s),
                   static_cast<lv_value_precise_t>(oy + (-p.lat_deg - min_y) * s)});
  }
  return out;
}

RouteListScreen::RouteListScreen(std::vector<RouteListRow> rows, std::string count, std::string order,
                                 std::string empty, ThemeMode mode, const LocalTime* local, int initial,
                                 std::optional<RouteSyncRow> sync)
    : mode_(mode), local_(local), rows_(std::move(rows)), count_(std::move(count)), order_(std::move(order)),
      sync_(std::move(sync)) {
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
  lv_obj_set_size(back_, 150, 40);
  lv_obj_set_clickable(back_, true);
  lv_obj_add_event_cb(back_, on_clicked, LV_EVENT_CLICKED, this);
  back_icon_ = make_label(back_, &lv_font_montserrat_14, LV_SYMBOL_LEFT);
  lv_obj_align(back_icon_, LV_ALIGN_LEFT_MID, 14, 0);
  title_ = make_label(back_, &hog_text_18, "Routes");
  lv_obj_align(title_, LV_ALIGN_LEFT_MID, 34, 0);
  count_label_ = make_label(root_, &hog_text_12, count_.c_str());
  lv_obj_align(count_label_, LV_ALIGN_TOP_RIGHT, -12, 36);
  order_label_ = make_label(root_, &hog_text_12, order_.c_str());
  lv_obj_set_pos(order_label_, 14, 61);

  list_ = lv_obj_create(root_);
  lv_obj_remove_style_all(list_);
  lv_obj_set_pos(list_, 0, kListTop);
  lv_obj_set_size(list_, kScreenW, kListBottom - kListTop);
  lv_obj_set_scrollbar_mode(list_, LV_SCROLLBAR_MODE_OFF);
  lv_obj_set_scroll_dir(list_, LV_DIR_VER);
  const int top = sync_ ? kRowH + kRowGap : 0;
  if (sync_) {
    sync_box_ = lv_obj_create(list_);
    lv_obj_remove_style_all(sync_box_);
    lv_obj_set_scrollable(sync_box_, false);
    lv_obj_set_size(sync_box_, kScreenW - 2 * kMargin, kRowH);
    lv_obj_set_pos(sync_box_, kMargin, 0);
    lv_obj_set_style_radius(sync_box_, 10, 0);
    lv_obj_set_style_bg_opa(sync_box_, LV_OPA_COVER, 0);
    lv_obj_set_clickable(sync_box_, true);
    // Short clicks only, so holding it does not also sync.
    lv_obj_add_event_cb(sync_box_, on_clicked, LV_EVENT_SHORT_CLICKED, this);
    lv_obj_add_event_cb(sync_box_, on_clicked, LV_EVENT_LONG_PRESSED, this);
    sync_icon_ = make_label(sync_box_, &lv_font_montserrat_14, LV_SYMBOL_REFRESH);
    lv_obj_align(sync_icon_, LV_ALIGN_LEFT_MID, 18, 0);
    const int text_x = 8 + kThumb + 8;
    const int text_w = kScreenW - 2 * kMargin - text_x - 8;
    sync_title_ = make_label(sync_box_, &hog_text_14, "");
    lv_label_set_long_mode(sync_title_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(sync_title_, text_w);
    lv_obj_set_pos(sync_title_, text_x, 7);
    sync_sub_ = make_label(sync_box_, &hog_text_12, "");
    lv_label_set_long_mode(sync_sub_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(sync_sub_, text_w);
    lv_obj_set_pos(sync_sub_, text_x, 26);
    sync_track_ = lv_obj_create(sync_box_);
    lv_obj_remove_style_all(sync_track_);
    lv_obj_set_size(sync_track_, text_w, 4);
    lv_obj_set_pos(sync_track_, text_x, 42);
    lv_obj_set_style_radius(sync_track_, 2, 0);
    lv_obj_set_style_bg_opa(sync_track_, LV_OPA_COVER, 0);
    lv_obj_set_clickable(sync_track_, false);
    sync_bar_ = lv_obj_create(sync_track_);
    lv_obj_remove_style_all(sync_bar_);
    lv_obj_set_pos(sync_bar_, 0, 0);
    lv_obj_set_style_radius(sync_bar_, 2, 0);
    lv_obj_set_style_bg_opa(sync_bar_, LV_OPA_COVER, 0);
    lv_obj_set_clickable(sync_bar_, false);
    for (lv_obj_t* o : {sync_icon_, sync_title_, sync_sub_}) lv_obj_set_clickable(o, false);
  }
  for (std::size_t i = 0; i < rows_.size(); ++i) {
    auto o = std::make_unique<RowObjs>();
    o->box = lv_obj_create(list_);
    lv_obj_remove_style_all(o->box);
    lv_obj_set_scrollable(o->box, false);
    lv_obj_set_size(o->box, kScreenW - 2 * kMargin, kRowH);
    lv_obj_set_pos(o->box, kMargin, top + static_cast<int>(i) * (kRowH + kRowGap));
    lv_obj_set_style_radius(o->box, 10, 0);
    lv_obj_set_style_bg_opa(o->box, LV_OPA_COVER, 0);
    lv_obj_set_clickable(o->box, true);
    lv_obj_add_event_cb(o->box, on_clicked, LV_EVENT_CLICKED, this);

    o->thumb = lv_obj_create(o->box);
    lv_obj_remove_style_all(o->thumb);
    lv_obj_set_scrollable(o->thumb, false);
    lv_obj_set_size(o->thumb, kThumb, kThumb);
    lv_obj_align(o->thumb, LV_ALIGN_LEFT_MID, 8, 0);
    lv_obj_set_style_radius(o->thumb, 6, 0);
    lv_obj_set_style_bg_opa(o->thumb, LV_OPA_COVER, 0);
    lv_obj_set_clickable(o->thumb, false);
    o->pts = fit_outline(rows_[i].outline, kThumb, kThumb, 5);
    o->line = lv_line_create(o->thumb);
    lv_obj_set_style_line_width(o->line, 2, 0);
    lv_obj_set_style_line_rounded(o->line, true, 0);
    lv_line_set_points(o->line, o->pts.data(), static_cast<uint32_t>(o->pts.size()));
    lv_obj_set_clickable(o->line, false);

    const int text_x = 8 + kThumb + 8;
    const int text_w = kScreenW - 2 * kMargin - text_x - 8;
    o->name = make_label(o->box, &hog_text_14, rows_[i].name.c_str());
    lv_label_set_long_mode(o->name, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(o->name, text_w);
    lv_obj_set_pos(o->name, text_x, 7);
    o->detail = make_label(o->box, &hog_text_12, rows_[i].detail.c_str());
    lv_obj_set_pos(o->detail, text_x, 28);
    o->tag = make_label(o->box, &hog_text_12, rows_[i].tag.c_str());
    lv_obj_align(o->tag, LV_ALIGN_TOP_RIGHT, -8, 28);
    objs_.push_back(std::move(o));
  }

  empty_label_ = make_label(root_, &hog_text_14, empty.c_str());
  lv_label_set_long_mode(empty_label_, LV_LABEL_LONG_MODE_WRAP);
  lv_obj_set_width(empty_label_, kScreenW - 40);
  lv_obj_set_style_text_align(empty_label_, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(empty_label_, LV_ALIGN_CENTER, 0, 0);
  lv_obj_set_hidden(empty_label_, !rows_.empty());
  if (sync_) lv_obj_align(empty_label_, LV_ALIGN_CENTER, 0, 30);

  hint_ = make_label(root_, &hog_text_12, "");
  lv_obj_align(hint_, LV_ALIGN_BOTTOM_MID, 0, -12);
  if (sync_) set_sync(*sync_);
  if (rows_.empty() && !sync_) {
    paint();
  } else {
    select(initial);
  }
}

RouteListScreen::~RouteListScreen() {
  if (tap_queued_) lv_async_call_cancel(run_tap, this);
  status_.reset();
  if (root_ != nullptr) lv_obj_delete(root_);
}

void RouteListScreen::update(const RideSnapshot& s) { status_->set(s, *local_, palette(mode_)); }

void RouteListScreen::next() {
  if (rows_.empty()) return;
  if (selected_ == kSync) {
    select(0);
  } else if (selected_ + 1 >= row_count()) {
    select(first_item());
  } else {
    select(selected_ + 1);
  }
}

void RouteListScreen::select(int row) {
  if (row == kSync && sync_) {
    selected_ = kSync;
    lv_obj_scroll_to_view(sync_box_, LV_ANIM_OFF);
  } else if (rows_.empty()) {
    if (!sync_) return;
    selected_ = kSync;
  } else {
    selected_ = std::clamp(row, 0, row_count() - 1);
    lv_obj_scroll_to_view(objs_[static_cast<std::size_t>(selected_)]->box, LV_ANIM_OFF);
  }
  paint();
}

void RouteListScreen::set_sync(const RouteSyncRow& r) {
  if (!sync_) return;
  sync_ = r;
  lv_label_set_text(sync_title_, r.title.c_str());
  lv_label_set_text(sync_sub_, r.sub.c_str());
  const bool bar = r.progress_pct >= 0;
  lv_obj_set_hidden(sync_track_, !bar);
  if (bar) {
    const int w = static_cast<int>(lv_obj_get_style_width(sync_track_, LV_PART_MAIN));
    lv_obj_set_size(sync_bar_, std::max(4, w * std::min(r.progress_pct, 100) / 100), 4);
  }
  paint_sync();
}

void RouteListScreen::paint_sync() {
  if (!sync_) return;
  const Palette& p = palette(mode_);
  const lv_color_t white = lv_color_hex(0xFFFFFF);
  const bool on = selected_ == kSync;
  lv_obj_set_style_bg_color(sync_box_, on ? p.accent : p.surface, 0);
  lv_obj_set_style_text_color(sync_icon_, on ? white : p.accent, 0);
  lv_obj_set_style_text_color(sync_title_, on ? white : p.text, 0);
  lv_obj_set_style_text_color(sync_sub_, on ? white : p.text_muted, 0);
  lv_obj_set_style_bg_color(sync_track_, on ? white : p.divider, 0);
  lv_obj_set_style_bg_opa(sync_track_, on ? LV_OPA_30 : LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(sync_bar_, on ? white : p.accent, 0);
}

void RouteListScreen::paint() {
  const Palette& p = palette(mode_);
  const lv_color_t white = lv_color_hex(0xFFFFFF);
  lv_obj_set_style_bg_color(root_, p.bg, 0);
  lv_obj_set_style_text_color(back_icon_, p.text_muted, 0);
  lv_obj_set_style_text_color(title_, p.text, 0);
  lv_obj_set_style_text_color(count_label_, p.text_muted, 0);
  lv_obj_set_style_text_color(order_label_, p.text_muted, 0);
  lv_obj_set_style_text_color(empty_label_, p.text_muted, 0);
  lv_obj_set_style_text_color(hint_, p.text_muted, 0);
  const char* hint = rows_.empty() && !sync_  ? "Hold Lap to go back"
                     : selected_ == kSync     ? "Start syncs    hold Start for options"
                                              : "Tap, or Lap moves    Start opens";
  if (std::string(lv_label_get_text(hint_)) != hint) lv_label_set_text(hint_, hint);
  paint_sync();
  for (std::size_t i = 0; i < objs_.size(); ++i) {
    const RowObjs& o = *objs_[i];
    const bool on = static_cast<int>(i) == selected_;
    lv_obj_set_style_bg_color(o.box, on ? p.accent : p.surface, 0);
    lv_obj_set_style_bg_color(o.thumb, on ? white : p.bg, 0);
    lv_obj_set_style_bg_opa(o.thumb, on ? LV_OPA_20 : LV_OPA_COVER, 0);
    lv_obj_set_style_line_color(o.line, on ? white : p.accent, 0);
    lv_obj_set_style_text_color(o.name, on ? white : p.text, 0);
    lv_obj_set_style_text_color(o.detail, on ? white : p.text_muted, 0);
    lv_obj_set_style_text_color(o.tag, on ? white : rows_[i].tag_ok ? kSuccessColor : p.text_muted, 0);
  }
}

void RouteListScreen::on_clicked(lv_event_t* e) {
  auto* self = static_cast<RouteListScreen*>(lv_event_get_user_data(e));
  const auto* target = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
  int tapped = kBack;
  for (std::size_t i = 0; i < self->objs_.size(); ++i) {
    if (self->objs_[i]->box == target) tapped = static_cast<int>(i);
  }
  if (target == self->sync_box_ && target != nullptr) {
    tapped = lv_event_get_code(e) == LV_EVENT_LONG_PRESSED ? kSyncHold : kSync;
    self->select(kSync);
  } else if (tapped != kBack) {
    self->select(tapped);
  }
  self->tapped_ = tapped;
  if (self->on_tap_ && !self->tap_queued_) {
    self->tap_queued_ = true;
    lv_async_call(run_tap, self);
  }
}

void RouteListScreen::run_tap(void* p) {
  auto* self = static_cast<RouteListScreen*>(p);
  self->tap_queued_ = false;
  if (self->on_tap_) {
    const std::function<void(int)> f = self->on_tap_;  // the call may delete this screen
    f(self->tapped_);
  }
}

}  // namespace hog
