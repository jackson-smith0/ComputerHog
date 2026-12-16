#include "ui/route_pages.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "core/map/map_reuse.hpp"
#include "core/nav/climbs.hpp"
#include "core/nav/route_geometry.hpp"
#include "core/ride/fields.hpp"
#include "ui/fonts/fonts.hpp"
#include "ui/nav_banner.hpp"

namespace hog {
namespace {

constexpr int kChartMinRangeM = 30;
constexpr double kClimbSegmentM = 100;
constexpr double kMetersPerMile = 1609.344;
constexpr double kFeetPerMeter = 3.2808399;

// Not clickable: touches reach the page under it, which watches for swipes.
lv_obj_t* plain_box(lv_obj_t* parent) {
  lv_obj_t* o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_set_scrollable(o, false);
  lv_obj_set_clickable(o, false);
  return o;
}

lv_obj_t* text(lv_obj_t* parent, const lv_font_t& font) {
  lv_obj_t* l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, &font, 0);
  lv_label_set_text(l, "");
  return l;
}

std::string fmt(const char* f, double v) {
  char buf[32];
  std::snprintf(buf, sizeof buf, f, v);
  return buf;
}

// "21.0 km" or "13.0 mi".
std::string long_distance(double m, Units u) {
  if (u == Units::kMetric) return fmt(m < 99950 ? "%.1f km" : "%.0f km", m / 1000);
  const double mi = m / kMetersPerMile;
  return fmt(mi < 99.95 ? "%.1f mi" : "%.0f mi", mi);
}

std::string short_distance(double m, Units u) {
  const FormattedField f = format_short_distance(m, u);
  return f.value + " " + f.unit;
}

// "116 m" or "381 ft".
std::string height(double m, Units u) {
  return u == Units::kMetric ? fmt("%.0f m", m) : fmt("%.0f ft", m * kFeetPerMeter);
}

}  // namespace

lv_color_t grade_band_color(int band) {
  switch (band) {
    case 0: return lv_color_hex(0x27AE60);
    case 1: return lv_color_hex(0xF2C94C);
    case 2: return lv_color_hex(0xF2994A);
    default: return lv_color_hex(0xEB5757);
  }
}

// ---- RouteView ----------------------------------------------------------------------------

RouteView::RouteView(lv_obj_t* parent, int w, int h) : w_(w), h_(h) {
  root_ = plain_box(parent);
  lv_obj_set_size(root_, w, h);
  lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, 0);
  message_label_ = text(root_, hog_text_18);
  lv_obj_center(message_label_);
  lv_obj_set_hidden(message_label_, true);
}

bool RouteView::show_message(const std::string& t, const Palette& p) {
  message_ = t;
  lv_obj_set_style_bg_color(root_, p.bg, 0);
  lv_label_set_text(message_label_, t.c_str());
  lv_obj_set_style_text_color(message_label_, p.text_muted, 0);
  lv_obj_set_hidden(message_label_, t.empty());
  if (!t.empty()) lv_obj_move_foreground(message_label_);
  return !t.empty();
}

// ---- ProfileChart -------------------------------------------------------------------------

ProfileChart::ProfileChart(lv_obj_t* parent) {
  obj_ = plain_box(parent);
  lv_obj_add_event_cb(obj_, on_draw, LV_EVENT_DRAW_MAIN, this);
}

void ProfileChart::set(std::vector<float> heights, std::vector<lv_color_t> colors,
                       std::optional<int> marker, lv_color_t marker_color) {
  heights_ = std::move(heights);
  colors_ = std::move(colors);
  marker_ = marker;
  marker_color_ = marker_color;
  lv_obj_invalidate(obj_);
}

void ProfileChart::on_draw(lv_event_t* e) {
  auto* self = static_cast<ProfileChart*>(lv_event_get_user_data(e));
  const std::size_t n = self->heights_.size();
  if (n == 0) return;
  lv_layer_t* layer = lv_event_get_layer(e);
  lv_area_t a;
  lv_obj_get_coords(self->obj_, &a);
  const int w = lv_area_get_width(&a);
  const int h = lv_area_get_height(&a);
  const auto [lo_it, hi_it] = std::minmax_element(self->heights_.begin(), self->heights_.end());
  const float lo = *lo_it;
  const float range = std::max(*hi_it - lo, static_cast<float>(kChartMinRangeM));
  const auto top_of = [&](float v) {
    return a.y2 - static_cast<int>(std::lround((v - lo) / range * (h - 10))) - 2;
  };

  lv_draw_rect_dsc_t dsc;
  lv_draw_rect_dsc_init(&dsc);
  dsc.bg_opa = LV_OPA_COVER;
  for (std::size_t i = 0; i < n; ++i) {
    lv_area_t col;
    col.x1 = a.x1 + static_cast<int>(i * static_cast<std::size_t>(w) / n);
    col.x2 = a.x1 + static_cast<int>((i + 1) * static_cast<std::size_t>(w) / n) - 1;
    col.y1 = top_of(self->heights_[i]);
    col.y2 = a.y2;
    dsc.bg_color = self->colors_[i < self->colors_.size() ? i : self->colors_.size() - 1];
    lv_draw_rect(layer, &dsc, &col);
  }

  if (self->marker_ && *self->marker_ >= 0 && static_cast<std::size_t>(*self->marker_) < n) {
    const std::size_t m = static_cast<std::size_t>(*self->marker_);
    const int x = a.x1 + static_cast<int>((2 * m + 1) * static_cast<std::size_t>(w) / (2 * n));
    const int y = top_of(self->heights_[m]);
    dsc.bg_color = self->marker_color_;
    lv_area_t line{x - 1, a.y1, x, a.y2};
    lv_draw_rect(layer, &dsc, &line);
    dsc.radius = LV_RADIUS_CIRCLE;
    dsc.border_width = 2;
    dsc.border_color = lv_color_hex(0xFFFFFF);
    lv_area_t dot{x - 6, y - 6, x + 6, y + 6};
    lv_draw_rect(layer, &dsc, &dot);
  }
}

// ---- MapView ------------------------------------------------------------------------------

MapView::MapView(lv_obj_t* parent, int w, int h) : RouteView(parent, w, h) {
  strip_ = plain_box(root_);
  lv_obj_set_size(strip_, w, kMapStripH);
  lv_obj_set_style_bg_opa(strip_, LV_OPA_COVER, 0);
  icon_ = std::make_unique<CueIcon>(strip_, 44);
  lv_obj_align(icon_->root(), LV_ALIGN_LEFT_MID, 10, 0);
  strip_value_ = text(strip_, hog_num_44);
  lv_obj_align(strip_value_, LV_ALIGN_LEFT_MID, 64, 2);
  strip_unit_ = text(strip_, hog_text_18);
  strip_word_ = text(strip_, hog_text_14);
  lv_obj_align(strip_word_, LV_ALIGN_RIGHT_MID, -10, 0);

  map_ = plain_box(root_);
  lv_obj_set_pos(map_, 0, kMapStripH);
  lv_obj_set_size(map_, w, h - kMapStripH);
  streets_ = std::make_unique<MapLayer>(map_, w, h - kMapStripH);
  ridden_ = lv_line_create(map_);
  ahead_ = lv_line_create(map_);
  for (lv_obj_t* l : {ridden_, ahead_}) lv_obj_set_style_line_rounded(l, true, 0);
  lv_obj_set_style_line_width(ridden_, 5, 0);
  lv_obj_set_style_line_width(ahead_, 8, 0);
  cue_dot_ = plain_box(map_);
  lv_obj_set_size(cue_dot_, 16, 16);
  lv_obj_set_style_radius(cue_dot_, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_opa(cue_dot_, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(cue_dot_, 4, 0);

  // A chevron pointing up at the rider's spot, two thirds of the way down.
  const int cx = w / 2;
  const int cy = 3 * (h - kMapStripH) / 4;
  rider_pts_ = {{cx, cy - 13}, {cx + 10, cy + 10}, {cx, cy + 4}, {cx - 10, cy + 10}, {cx, cy - 13}};
  rider_ = lv_line_create(map_);
  lv_line_set_points(rider_, rider_pts_.data(), static_cast<std::uint32_t>(rider_pts_.size()));
  lv_obj_set_style_line_width(rider_, 5, 0);
  lv_obj_set_style_line_rounded(rider_, true, 0);

  credit_ = text(map_, hog_text_12);
  lv_label_set_text(credit_, "\xC2\xA9 OpenStreetMap");
  lv_obj_align(credit_, LV_ALIGN_BOTTOM_RIGHT, -4, -2);
  streets_->set_credit(credit_);  // shown with the streets, also when a drawing lands later
  lv_obj_set_hidden(credit_, true);
}

void MapView::update(const RideSnapshot& s, const Navigator* nav, const Palette& p, Units u) {
  ridden_pts_.clear();
  ahead_pts_.clear();
  // Without a route the page still shows the streets around the rider, when there are maps.
  const bool free_ride = nav == nullptr;
  const char* why = free_ride && map_source() == nullptr ? "No route or map loaded"
                    : !s.rider_pos                       ? "Waiting for GPS"
                                                         : "";
  const bool hidden = show_message(why, p);
  lv_obj_set_hidden(strip_, hidden);
  lv_obj_set_hidden(map_, hidden);
  if (hidden) return;
  if (free_ride) {
    update_free(s, p);
    return;
  }

  // Strip: the next turn, or where the rider stands.
  lv_obj_set_style_bg_color(strip_, p.surface, 0);
  const bool turn = s.next_cue && s.turn_distance_m;
  lv_obj_set_hidden(icon_->root(), !turn);
  lv_obj_set_hidden(strip_value_, !turn);
  lv_obj_set_hidden(strip_unit_, !turn);
  for (lv_obj_t* l : {strip_value_, strip_unit_, strip_word_}) lv_obj_set_style_text_color(l, p.text, 0);
  if (turn) {
    icon_->set_kind(*s.next_cue, p.accent);
    const FormattedField d = format_short_distance(*s.turn_distance_m, u);
    lv_label_set_text(strip_value_, d.value.c_str());
    lv_label_set_text(strip_unit_, d.unit.c_str());
    lv_obj_align_to(strip_unit_, strip_value_, LV_ALIGN_OUT_RIGHT_BOTTOM, 4, -8);
    lv_label_set_text(strip_word_, cue_word(*s.next_cue));
    lv_obj_align(strip_word_, LV_ALIGN_RIGHT_MID, -10, 0);
  } else {
    lv_label_set_text(strip_word_, s.route_finished ? "Finished" : s.off_course ? "Off course" : "On route");
    lv_obj_align(strip_word_, LV_ALIGN_LEFT_MID, 14, 0);
  }

  // Map.
  const int mh = h_ - kMapStripH;
  lv_obj_set_style_bg_color(map_, p.bg, 0);
  lv_obj_set_style_bg_opa(map_, LV_OPA_COVER, 0);
  const double ahead = choose_map_span(s.turn_distance_m, s.speed_mps);
  // Heading up, held steady against GNSS course wobble so the streets are not redrawn on every
  // fix (core/map/map_reuse.hpp).
  const float heading = steady_heading(view_heading_, s.heading_deg.value_or(0), kHeadingHoldDeg);
  view_heading_ = heading;
  const MapGeometry g = map_geometry(nav->course(), *s.rider_pos, heading, s.route_along_m, ahead, w_, mh);
  // Streets under the route, with the same projection as map_geometry().
  const double rider_y = 3.0 * mh / 4.0;
  const bool dark = lv_color_eq(p.bg, palette(ThemeMode::kDark).bg);
  streets_->show(*s.rider_pos, heading, rider_y / ahead, w_ / 2.0, rider_y, dark);
  lv_obj_set_style_text_color(credit_, p.text_muted, 0);
  for (const ScreenPoint& q : g.ridden) ridden_pts_.push_back({q.x, q.y});
  for (const ScreenPoint& q : g.ahead) ahead_pts_.push_back({q.x, q.y});
  lv_line_set_points(ridden_, ridden_pts_.data(), static_cast<std::uint32_t>(ridden_pts_.size()));
  lv_line_set_points(ahead_, ahead_pts_.data(), static_cast<std::uint32_t>(ahead_pts_.size()));
  lv_obj_set_style_line_color(ridden_, p.text_muted, 0);
  lv_obj_set_style_line_color(ahead_, p.accent, 0);
  lv_obj_set_hidden(cue_dot_, !g.next_cue);
  if (g.next_cue) {
    lv_obj_set_pos(cue_dot_, g.next_cue->x - 8, g.next_cue->y - 8);
    lv_obj_set_style_bg_color(cue_dot_, p.bg, 0);
    lv_obj_set_style_border_color(cue_dot_, p.text, 0);
  }
  lv_obj_set_style_line_color(rider_, p.text, 0);
}

void MapView::update_free(const RideSnapshot& s, const Palette& p) {
  lv_obj_set_style_bg_color(strip_, p.surface, 0);
  lv_obj_set_hidden(icon_->root(), true);
  lv_obj_set_hidden(strip_value_, true);
  lv_obj_set_hidden(strip_unit_, false);
  for (lv_obj_t* l : {strip_value_, strip_unit_, strip_word_}) lv_obj_set_style_text_color(l, p.text, 0);
  const float heading = steady_heading(view_heading_, s.heading_deg.value_or(0), kHeadingHoldDeg);
  view_heading_ = heading;
  static constexpr const char* kPoints[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
  const int octant = static_cast<int>(std::lround(heading / 45.0f)) % 8;
  // The heading is shown once it is known (moving, or 10 m from where the fixes started).
  lv_label_set_text(strip_unit_, s.heading_deg ? (std::string("Heading ") + kPoints[(octant + 8) % 8]).c_str() : "");
  lv_obj_align(strip_unit_, LV_ALIGN_LEFT_MID, 14, 0);
  lv_label_set_text(strip_word_, "No route");
  lv_obj_align(strip_word_, LV_ALIGN_RIGHT_MID, -10, 0);
  lv_obj_set_style_text_color(strip_word_, p.text_muted, 0);

  const int mh = h_ - kMapStripH;
  lv_obj_set_style_bg_color(map_, p.bg, 0);
  lv_obj_set_style_bg_opa(map_, LV_OPA_COVER, 0);
  const double ahead = choose_map_span(std::nullopt, s.speed_mps);
  const double rider_y = 3.0 * mh / 4.0;
  const bool dark = lv_color_eq(p.bg, palette(ThemeMode::kDark).bg);
  streets_->show(*s.rider_pos, heading, rider_y / ahead, w_ / 2.0, rider_y, dark);
  lv_obj_set_style_text_color(credit_, p.text_muted, 0);
  ridden_pts_.clear();
  ahead_pts_.clear();
  lv_line_set_points(ridden_, ridden_pts_.data(), 0);
  lv_line_set_points(ahead_, ahead_pts_.data(), 0);
  lv_obj_set_hidden(cue_dot_, true);
  lv_obj_set_style_line_color(rider_, p.text, 0);
}

// ---- ElevationView ------------------------------------------------------------------------

ElevationView::ElevationView(lv_obj_t* parent, int w, int h) : RouteView(parent, w, h) {
  title_ = text(root_, hog_text_12);
  lv_obj_set_style_text_letter_space(title_, 1, 0);
  lv_label_set_text(title_, "ELEVATION");
  lv_obj_set_pos(title_, 8, 6);
  totals_ = text(root_, hog_text_14);
  lv_obj_align(totals_, LV_ALIGN_TOP_RIGHT, -8, 4);
  chart_ = std::make_unique<ProfileChart>(root_);
  lv_obj_set_pos(chart_->obj(), 8, 30);
  lv_obj_set_size(chart_->obj(), w - 16, h - 38);
}

void ElevationView::update(const RideSnapshot& s, const Navigator* nav, const Palette& p, Units u) {
  const char* why = nav == nullptr                       ? "No route loaded"
                    : !nav->course().has_elevation       ? "No elevation in this route"
                                                         : "";
  const bool hidden = show_message(why, p);
  for (lv_obj_t* o : {title_, totals_, chart_->obj()}) lv_obj_set_hidden(o, hidden);
  if (hidden) return;

  const Course& c = nav->course();
  const double length = c.length_m();
  lv_obj_set_style_text_color(title_, p.text_muted, 0);
  lv_obj_set_style_text_color(totals_, p.text, 0);
  lv_label_set_text(totals_, (long_distance(length, u) + "   " + height(c.total_ascent_m(), u)).c_str());
  lv_obj_align(totals_, LV_ALIGN_TOP_RIGHT, -8, 4);

  const int columns = std::max(1, (w_ - 16) / 2);
  std::vector<float> heights = sample_profile(c, 0, length, columns);
  std::vector<lv_color_t> colors;
  std::optional<int> marker;
  for (int i = 0; i < columns; ++i) {
    const double d = columns == 1 ? 0 : length * i / (columns - 1);
    const bool ridden = s.rider_pos && d <= s.route_along_m;
    colors.push_back(ridden ? p.accent : p.text_muted);
    if (ridden) marker = i;
  }
  chart_->set(std::move(heights), std::move(colors), marker, p.text);
}

// ---- ClimbView ----------------------------------------------------------------------------

ClimbView::ClimbView(lv_obj_t* parent, int w, int h) : RouteView(parent, w, h) {
  title_ = text(root_, hog_text_18);
  lv_obj_set_pos(title_, 8, 4);
  detail_ = text(root_, hog_text_14);
  lv_obj_set_pos(detail_, 8, 28);
  chart_ = std::make_unique<ProfileChart>(root_);
  lv_obj_set_pos(chart_->obj(), 8, 52);
  lv_obj_set_size(chart_->obj(), w - 16, h - 60);
}

void ClimbView::update(const RideSnapshot& s, const Navigator* nav, const Palette& p, Units u) {
  const Climb* climb = nav != nullptr ? nav->current_or_next_climb() : nullptr;
  const char* why = nav == nullptr                     ? "No route loaded"
                    : !nav->course().has_elevation       ? "No elevation in this route"
                    : climb == nullptr                   ? "No climbs ahead"
                                                         : "";
  const bool hidden = show_message(why, p);
  for (lv_obj_t* o : {title_, detail_, chart_->obj()}) lv_obj_set_hidden(o, hidden);
  if (hidden) return;

  const Course& c = nav->course();
  const std::size_t index = static_cast<std::size_t>(climb - nav->climbs().data()) + 1;
  lv_obj_set_style_text_color(title_, p.text, 0);
  lv_obj_set_style_text_color(detail_, p.text_muted, 0);
  lv_label_set_text(title_, ("CLIMB " + std::to_string(index) + " of " +
                             std::to_string(nav->climbs().size())).c_str());
  const double along = s.route_along_m;
  std::string detail;
  if (along < climb->start_m) {
    detail = "Starts in " + short_distance(climb->start_m - along, u) + "   " +
             height(climb->gain_m, u) + "   " + fmt("%.0f%%", climb->avg_grade_pct);
  } else {
    detail = short_distance(s.climb_remaining_m.value_or(climb->end_m - along), u) + " and " +
             height(s.climb_ascent_left_m.value_or(0), u) + " to the top";
  }
  lv_label_set_text(detail_, detail.c_str());

  const int columns = std::max(1, (w_ - 16) / 2);
  const double len = climb->end_m - climb->start_m;
  std::vector<float> heights = sample_profile(c, climb->start_m, climb->end_m, columns);
  std::vector<lv_color_t> colors;
  std::optional<int> marker;
  for (int i = 0; i < columns; ++i) {
    const double d = climb->start_m + (columns == 1 ? 0 : len * i / (columns - 1));
    // Gradient of the 100 m segment this column falls in.
    const double seg0 = climb->start_m + std::floor((d - climb->start_m) / kClimbSegmentM) * kClimbSegmentM;
    const double seg1 = std::min(seg0 + kClimbSegmentM, climb->end_m);
    const auto e0 = elevation_at(c, seg0);
    const auto e1 = elevation_at(c, seg1);
    const float grade = (e0 && e1 && seg1 > seg0) ? static_cast<float>((*e1 - *e0) / (seg1 - seg0) * 100) : 0.f;
    colors.push_back(grade_band_color(grade_band(grade)));
    if (along >= d) marker = i;
  }
  if (along < climb->start_m || along > climb->end_m) marker.reset();
  chart_->set(std::move(heights), std::move(colors), marker, p.text);
}

std::unique_ptr<RouteView> make_route_view(PageKind kind, lv_obj_t* parent, int w, int h) {
  switch (kind) {
    case PageKind::kMap: return std::make_unique<MapView>(parent, w, h);
    case PageKind::kElevation: return std::make_unique<ElevationView>(parent, w, h);
    case PageKind::kClimb: return std::make_unique<ClimbView>(parent, w, h);
    case PageKind::kData: break;
  }
  return nullptr;
}

}  // namespace hog
