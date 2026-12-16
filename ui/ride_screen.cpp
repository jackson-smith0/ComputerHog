#include "ui/ride_screen.hpp"

#include <utility>

#include "ui/fonts/fonts.hpp"

namespace hog {
namespace {

constexpr int kScreenW = 240;
constexpr int kScreenH = 320;
constexpr int kGap = 2;
constexpr int kDot = 6;

// Not clickable: a touch on it reaches what is under it (a page, or the screen for a swipe down
// from the top).
lv_obj_t* plain_box(lv_obj_t* parent) {
  lv_obj_t* o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_set_scrollable(o, false);
  lv_obj_set_clickable(o, false);
  return o;
}

}  // namespace

RideScreen::RideScreen(std::vector<PageLayout> pages, Units units, const LocalTime* local)
    : layouts_(std::move(pages)), units_(units), local_(local) {
  root_ = lv_obj_create(nullptr);
  lv_obj_remove_style_all(root_);
  lv_obj_set_scrollable(root_, false);
  lv_obj_set_size(root_, kScreenW, kScreenH);
  lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, 0);

  status_ = std::make_unique<StatusBar>(root_);
  // A touch on the status bar reaches the screen: a swipe down from there opens the ride menu.
  lv_obj_add_event_cb(root_, on_gesture, LV_EVENT_GESTURE, this);
  lv_obj_add_event_cb(root_, on_pressed, LV_EVENT_PRESSED, this);

  pages_box_ = plain_box(root_);
  lv_obj_set_pos(pages_box_, 0, kStatusBarH);
  lv_obj_set_size(pages_box_, kScreenW, kScreenH - kStatusBarH);

  // Above the fields, below the status bar items and the lap banner.
  nav_ = std::make_unique<NavBanner>(root_, 6, kStatusBarH + 6, kScreenW - 12);

  dots_ = plain_box(root_);
  lv_obj_set_size(dots_, LV_SIZE_CONTENT, kDot);
  lv_obj_set_flex_flow(dots_, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(dots_, 4, 0);
  // Centered in the status bar, where it cannot cover a value.
  lv_obj_align(dots_, LV_ALIGN_TOP_MID, 0, (kStatusBarH - kDot) / 2);
  // Centre of the status bar, in place of the page dots while the ride is not running. That
  // spot is free whatever layout the rider picked.
  chip_ = lv_label_create(root_);
  lv_obj_set_style_text_font(chip_, &hog_text_12, 0);
  lv_obj_set_style_text_letter_space(chip_, 1, 0);
  lv_obj_set_style_bg_opa(chip_, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(chip_, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_pad_hor(chip_, 10, 0);
  lv_obj_set_style_pad_ver(chip_, 1, 0);
  lv_obj_align(chip_, LV_ALIGN_TOP_MID, 0, 1);
  lv_label_set_text(chip_, "");

  banner_ = plain_box(root_);
  lv_obj_set_size(banner_, kScreenW - 24, 64);
  lv_obj_align(banner_, LV_ALIGN_CENTER, 0, kStatusBarH / 2);
  lv_obj_set_style_radius(banner_, 14, 0);
  lv_obj_set_style_bg_opa(banner_, LV_OPA_COVER, 0);
  lv_obj_set_style_shadow_width(banner_, 16, 0);
  lv_obj_set_style_shadow_opa(banner_, LV_OPA_40, 0);
  banner_title_ = lv_label_create(banner_);
  lv_obj_set_style_text_font(banner_title_, &hog_text_18, 0);
  lv_obj_set_style_text_color(banner_title_, lv_color_hex(0xFFFFFF), 0);
  lv_obj_align(banner_title_, LV_ALIGN_LEFT_MID, 16, 0);
  banner_value_ = lv_label_create(banner_);
  lv_obj_set_style_text_font(banner_value_, &hog_num_44, 0);
  lv_obj_set_style_text_color(banner_value_, lv_color_hex(0xFFFFFF), 0);
  lv_obj_align(banner_value_, LV_ALIGN_RIGHT_MID, -16, 2);
  lv_obj_set_hidden(banner_, true);

  // Above everything else on the ride screen, including the lap banner.
  alert_ = plain_box(root_);
  lv_obj_set_size(alert_, kScreenW - 24, 168);
  lv_obj_align(alert_, LV_ALIGN_CENTER, 0, kStatusBarH / 2);
  lv_obj_set_style_radius(alert_, 18, 0);
  lv_obj_set_style_bg_opa(alert_, LV_OPA_COVER, 0);
  lv_obj_set_style_shadow_width(alert_, 20, 0);
  lv_obj_set_style_shadow_opa(alert_, LV_OPA_50, 0);
  alert_icon_ = plain_box(alert_);
  lv_obj_set_size(alert_icon_, 84, 84);
  lv_obj_align(alert_icon_, LV_ALIGN_TOP_MID, 0, 22);
  lv_obj_add_event_cb(alert_icon_, draw_alert_icon, LV_EVENT_DRAW_MAIN, this);
  alert_label_ = lv_label_create(alert_);
  lv_obj_set_style_text_font(alert_label_, &hog_text_18, 0);
  lv_obj_set_style_text_letter_space(alert_label_, 2, 0);
  lv_obj_align(alert_label_, LV_ALIGN_BOTTOM_MID, 0, -20);
  lv_obj_set_hidden(alert_, true);

  build_pages(layouts_);
  show_page(0);
  set_theme(mode_);
}

void RideScreen::build_pages(const std::vector<PageLayout>& layouts) {
  pages_.clear();
  lv_obj_clean(pages_box_);
  lv_obj_clean(dots_);
  dot_objs_.clear();
  const int page_h = kScreenH - kStatusBarH;
  for (const PageLayout& layout : layouts) {
    Page page;
    page.kind = layout.kind;
    page.container = plain_box(pages_box_);
    lv_obj_set_size(page.container, kScreenW, page_h);
    lv_obj_set_style_bg_opa(page.container, LV_OPA_COVER, 0);  // shows through the gaps
    lv_obj_set_clickable(page.container, true);
    // LVGL passes a gesture up to the first ancestor that does not bubble it, which for a
    // child object is the screen by default. Stop it here so on_gesture sees it.
    lv_obj_set_gesture_bubble(page.container, false);
    lv_obj_add_event_cb(page.container, on_gesture, LV_EVENT_GESTURE, this);
    lv_obj_add_event_cb(page.container, on_pressed, LV_EVENT_PRESSED, this);
    lv_obj_add_event_cb(page.container, on_long_pressed, LV_EVENT_LONG_PRESSED, this);
    page.config_index = layout.config_index;
    page.view = make_route_view(layout.kind, page.container, kScreenW, route_view_height(page_h, kGap, static_cast<int>(layout.rows.size())));
    for (const CellRect& rect : compute_cells(layout, kScreenW, page_h, kGap)) {
      page.fields.push_back(std::make_unique<FieldView>(page.container, rect));
      page.ids.push_back(rect.field);
    }
    pages_.push_back(std::move(page));
  }
  for (std::size_t i = 0; i < pages_.size(); ++i) {
    lv_obj_t* d = plain_box(dots_);
    lv_obj_set_size(d, kDot, kDot);
    lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
    dot_objs_.push_back(d);
  }
}

void RideScreen::set_route_loaded(bool loaded) {
  const bool newly = loaded && !route_loaded_;
  route_loaded_ = loaded;
  bool has_map = false;
  for (const PageLayout& l : layouts_) has_map = has_map || l.kind == PageKind::kMap;
  const bool want = loaded && !has_map;
  if (want == auto_map_) {
    // A route just loaded: the rider's own map page comes up, as the automatic one would.
    if (newly && has_map) {
      for (std::size_t i = 0; i < pages_.size(); ++i) {
        if (pages_[i].kind == PageKind::kMap) {
          show_page(static_cast<int>(i));
          break;
        }
      }
    }
    return;
  }
  auto_map_ = want;
  std::vector<PageLayout> pages;
  if (want) pages.push_back(default_map_page());
  pages.insert(pages.end(), layouts_.begin(), layouts_.end());
  build_pages(pages);
  show_page(0);
}

void RideScreen::set_pages(std::vector<PageLayout> pages, int keep_config) {
  layouts_ = std::move(pages);
  // The automatic MAP page follows the new list: shown with a route only when no map page is.
  bool has_map = false;
  for (const PageLayout& l : layouts_) has_map = has_map || l.kind == PageKind::kMap;
  auto_map_ = route_loaded_ && !has_map;
  std::vector<PageLayout> shown;
  if (auto_map_) shown.push_back(default_map_page());
  shown.insert(shown.end(), layouts_.begin(), layouts_.end());
  build_pages(shown);
  int index = 0;
  for (std::size_t i = 0; i < pages_.size(); ++i) {
    if (keep_config >= 0 && pages_[i].config_index == keep_config) index = static_cast<int>(i);
  }
  show_page(index);
  set_theme(mode_);
}

int RideScreen::page_config_index() const {
  return pages_.empty() ? -1 : pages_[static_cast<std::size_t>(page_)].config_index;
}

void RideScreen::on_long_pressed(lv_event_t* e) {
  auto* self = static_cast<RideScreen*>(lv_event_get_user_data(e));
  // A finger that came down to swipe the ride menu open is not a hold on the page, and nor is
  // one still down after a swipe (the gesture cleared press_y_).
  if (self->press_y_ == kNoPress || self->press_y_ < kPullDownZoneH) return;
  if (self->on_hold_) {
    // Opening the editor loads another screen; this one stays, so it is safe inside the event.
    self->on_hold_(self->page_config_index());
  }
}

PageKind RideScreen::page_kind() const {
  return pages_.empty() ? PageKind::kData : pages_[static_cast<std::size_t>(page_)].kind;
}

std::string RideScreen::route_view_message() const {
  if (pages_.empty() || !pages_[static_cast<std::size_t>(page_)].view) return "";
  return pages_[static_cast<std::size_t>(page_)].view->message();
}

std::size_t RideScreen::map_point_count() const {
  if (page_kind() != PageKind::kMap) return 0;
  // Only map pages hold a MapView, so this cast cannot go wrong.
  return static_cast<const MapView*>(pages_[static_cast<std::size_t>(page_)].view.get())->point_count();
}

RideScreen::~RideScreen() {
  if (root_ != nullptr) lv_obj_delete(root_);
}

void RideScreen::on_pressed(lv_event_t* e) {
  auto* self = static_cast<RideScreen*>(lv_event_get_user_data(e));
  lv_point_t p;
  lv_indev_get_point(lv_indev_active(), &p);
  self->press_y_ = p.y;
}

void RideScreen::on_gesture(lv_event_t* e) {
  auto* self = static_cast<RideScreen*>(lv_event_get_user_data(e));
  const lv_dir_t dir = lv_indev_get_gesture_dir(lv_indev_active());
  if (dir == LV_DIR_LEFT) self->next_page();
  if (dir == LV_DIR_RIGHT) self->prev_page();
  const bool from_top = self->press_y_ < kPullDownZoneH;
  // Each press must record its own start: a press that never reached on_pressed must not
  // reuse an old one.
  self->press_y_ = kNoPress;
  if (dir == LV_DIR_BOTTOM && from_top && self->on_pull_down_) {
    // Opening the menu loads another screen; this one stays, so it is safe inside the event.
    self->on_pull_down_();
  }
}

void RideScreen::show_page(int index) {
  page_ = index;
  for (std::size_t i = 0; i < pages_.size(); ++i) {
    if (static_cast<int>(i) == page_) {
      lv_obj_set_hidden(pages_[i].container, false);
    } else {
      lv_obj_set_hidden(pages_[i].container, true);
    }
  }
  apply_theme_to_frame();
  nav_->show(nav_prompt_, units_, palette(mode_), page_kind() != PageKind::kMap);
  update(last_);
}

void RideScreen::next_page() {
  if (pages_.empty()) return;
  show_page((page_ + 1) % static_cast<int>(pages_.size()));
}

void RideScreen::prev_page() {
  if (pages_.empty()) return;
  const int n = static_cast<int>(pages_.size());
  show_page((page_ + n - 1) % n);
}

void RideScreen::set_theme(ThemeMode m) {
  mode_ = m;
  apply_theme_to_frame();
  chip_state_.reset();
  nav_->show(nav_prompt_, units_, palette(mode_), page_kind() != PageKind::kMap);
  update(last_);
}

void RideScreen::apply_theme_to_frame() {
  const Palette& p = palette(mode_);
  lv_obj_set_style_bg_color(root_, p.bg, 0);
  lv_obj_set_style_bg_color(banner_, p.accent, 0);
  for (const Page& page : pages_) lv_obj_set_style_bg_color(page.container, p.divider, 0);
  for (std::size_t i = 0; i < dot_objs_.size(); ++i) {
    const bool active = static_cast<int>(i) == page_;
    lv_obj_set_style_bg_color(dot_objs_[i], active ? p.text : p.text_muted, 0);
    lv_obj_set_style_bg_opa(dot_objs_[i], active ? LV_OPA_COVER : LV_OPA_50, 0);
  }
}

void RideScreen::apply_chip(RideTimer::State state) {
  if (chip_state_ == state) return;
  chip_state_ = state;
  const Palette& p = palette(mode_);
  using S = RideTimer::State;
  const char* text = "";
  lv_color_t bg = p.accent;
  lv_color_t fg = lv_color_hex(0xFFFFFF);
  switch (state) {
    case S::kIdle: text = "PRESS START"; break;
    case S::kPaused: text = "PAUSED"; bg = p.paused; fg = lv_color_hex(0x0B0D10); break;
    case S::kAutoPaused: text = "AUTO PAUSE"; bg = p.paused; fg = lv_color_hex(0x0B0D10); break;
    case S::kStopped: text = "SAVED"; bg = p.text_muted; break;
    case S::kRunning: break;
  }
  lv_obj_set_hidden(dots_, state != S::kRunning);
  if (state == S::kRunning) {
    lv_obj_set_hidden(chip_, true);
    return;
  }
  lv_label_set_text(chip_, text);
  lv_obj_set_style_bg_color(chip_, bg, 0);
  lv_obj_set_style_text_color(chip_, fg, 0);
  lv_obj_set_hidden(chip_, false);
}

void RideScreen::show_banner(const std::string& title, const std::string& value) {
  lv_label_set_text(banner_title_, title.c_str());
  lv_label_set_text(banner_value_, value.c_str());
  lv_obj_set_hidden(banner_, false);
}

void RideScreen::hide_banner() { lv_obj_set_hidden(banner_, true); }

void RideScreen::show_state_alert(StateAlert kind) {
  alert_kind_ = kind;
  const Palette& p = palette(mode_);
  const bool resumed = kind == StateAlert::kResumed;
  // Dark ink on the yellow, white on the green: the same pairs as the state chip and the
  // back-on-course banner.
  const lv_color_t ink = resumed ? lv_color_hex(0xFFFFFF) : lv_color_hex(0x0B0D10);
  lv_obj_set_style_bg_color(alert_, resumed ? kSuccessColor : p.paused, 0);
  lv_obj_set_style_text_color(alert_label_, ink, 0);
  alert_ink_ = ink;
  lv_label_set_text(alert_label_, kind == StateAlert::kResumed     ? "RESUMED"
                                  : kind == StateAlert::kAutoPaused ? "AUTO PAUSE"
                                                                    : "PAUSED");
  lv_obj_invalidate(alert_icon_);
  lv_obj_set_hidden(alert_, false);
}

void RideScreen::hide_state_alert() { lv_obj_set_hidden(alert_, true); }

bool RideScreen::state_alert_visible() const { return !lv_obj_is_hidden(alert_); }

std::string RideScreen::state_alert_text() const { return lv_label_get_text(alert_label_); }

void RideScreen::draw_alert_icon(lv_event_t* e) {
  auto* self = static_cast<RideScreen*>(lv_event_get_user_data(e));
  lv_obj_t* icon = static_cast<lv_obj_t*>(lv_event_get_target(e));
  lv_layer_t* layer = lv_event_get_layer(e);
  lv_area_t a;
  lv_obj_get_coords(icon, &a);
  const lv_color_t ink = self->alert_ink_;
  const int32_t w = lv_area_get_width(&a);
  const int32_t h = lv_area_get_height(&a);
  if (self->alert_kind_ == StateAlert::kResumed) {
    // A play triangle, nudged right so it looks centred.
    lv_draw_triangle_dsc_t t;
    lv_draw_triangle_dsc_init(&t);
    t.color = ink;
    t.opa = LV_OPA_COVER;
    t.p[0] = {static_cast<lv_value_precise_t>(a.x1 + w * 0.22f), static_cast<lv_value_precise_t>(a.y1)};
    t.p[1] = {static_cast<lv_value_precise_t>(a.x1 + w * 0.22f), static_cast<lv_value_precise_t>(a.y1 + h)};
    t.p[2] = {static_cast<lv_value_precise_t>(a.x1 + w * 0.95f), static_cast<lv_value_precise_t>(a.y1 + h / 2)};
    lv_draw_triangle(layer, &t);
    return;
  }
  // Two pause bars.
  lv_draw_rect_dsc_t r;
  lv_draw_rect_dsc_init(&r);
  r.bg_color = ink;
  r.bg_opa = LV_OPA_COVER;
  r.radius = 6;
  const int32_t bar = w * 30 / 100;
  const int32_t gap = w - 2 * bar - w * 16 / 100;
  lv_area_t left{a.x1 + w * 8 / 100, a.y1, a.x1 + w * 8 / 100 + bar - 1, a.y2};
  lv_area_t right{left.x2 + 1 + gap, a.y1, left.x2 + gap + bar, a.y2};
  lv_draw_rect(layer, &r, &left);
  lv_draw_rect(layer, &r, &right);
}

bool RideScreen::banner_visible() const { return !lv_obj_is_hidden(banner_); }

std::string RideScreen::banner_text() const {
  return std::string(lv_label_get_text(banner_title_)) + " " + lv_label_get_text(banner_value_);
}

void RideScreen::show_nav(const NavPrompt& p, Units units) {
  nav_prompt_ = p;
  nav_->show(p, units, palette(mode_), page_kind() != PageKind::kMap);
}

bool RideScreen::nav_visible() const { return nav_->visible(); }

std::string RideScreen::nav_text() const { return nav_->text(); }

void RideScreen::update(const RideSnapshot& s) {
  last_ = s;
  const Navigator* nav = engine_ != nullptr ? engine_->navigator() : nullptr;
  const Palette& p = palette(mode_);
  status_->set(s, *local_, p);
  if (!pages_.empty()) {
    Page& page = pages_[static_cast<std::size_t>(page_)];
    if (page.view) page.view->update(s, nav, p, units_);
    for (std::size_t i = 0; i < page.fields.size(); ++i) {
      page.fields[i]->set(format_field(page.ids[i], s, units_, *local_), p);
    }
  }
  apply_chip(s.state);
}

}  // namespace hog
