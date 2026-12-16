#pragma once

#include <lvgl.h>

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/nav/navigator.hpp"
#include "core/ride/profile.hpp"
#include "core/ride/snapshot.hpp"
#include "ui/cue_icon.hpp"
#include "ui/layout.hpp"
#include "ui/map_layer.hpp"
#include "ui/theme.hpp"

namespace hog {

// Height of the next-turn strip at the top of the map view.
inline constexpr int kMapStripH = 60;

// Colour of a gradient band from grade_band(): green, yellow, orange, red.
lv_color_t grade_band_color(int band);

// The upper part of a route page. Each view owns its LVGL objects inside a w x h box and
// redraws from the snapshot and the navigator (null when no route is loaded).
// Holds raw `this` in LVGL callbacks, so views are neither copyable nor movable.
class RouteView {
 public:
  virtual ~RouteView() = default;
  RouteView(const RouteView&) = delete;
  RouteView& operator=(const RouteView&) = delete;

  virtual void update(const RideSnapshot& s, const Navigator* nav, const Palette& p, Units u) = 0;
  // The text shown instead of the view ("No route loaded"), empty while it draws the route.
  const std::string& message() const { return message_; }

 protected:
  RouteView(lv_obj_t* parent, int w, int h);
  // Shows `text` centred over the view and returns true when it is not empty.
  bool show_message(const std::string& text, const Palette& p);

  lv_obj_t* root_;
  int w_, h_;

 private:
  lv_obj_t* message_label_;
  std::string message_;
};

// A vertical bar per column, for elevation and climb profiles.
class ProfileChart {
 public:
  explicit ProfileChart(lv_obj_t* parent);
  ProfileChart(const ProfileChart&) = delete;
  ProfileChart& operator=(const ProfileChart&) = delete;

  lv_obj_t* obj() const { return obj_; }
  void set(std::vector<float> heights, std::vector<lv_color_t> colors, std::optional<int> marker,
           lv_color_t marker_color);

 private:
  static void on_draw(lv_event_t* e);

  lv_obj_t* obj_;
  std::vector<float> heights_;
  std::vector<lv_color_t> colors_;
  std::optional<int> marker_;
  lv_color_t marker_color_{};
};

// Heading-up route line around the rider over the street map (when maps are loaded, see
// set_map_source()), with the next turn in a strip at the top.
class MapView : public RouteView {
 public:
  MapView(lv_obj_t* parent, int w, int h);
  void update(const RideSnapshot& s, const Navigator* nav, const Palette& p, Units u) override;
  std::size_t point_count() const { return ridden_pts_.size() + ahead_pts_.size(); }
  const MapLayer& streets() const { return *streets_; }

 private:
  void update_free(const RideSnapshot& s, const Palette& p);
  lv_obj_t* strip_;
  std::unique_ptr<CueIcon> icon_;
  lv_obj_t* strip_value_;
  lv_obj_t* strip_unit_;
  lv_obj_t* strip_word_;
  lv_obj_t* map_;
  std::unique_ptr<MapLayer> streets_;
  // The heading the map is turned to, held within kHeadingHoldDeg of the course.
  static constexpr float kHeadingHoldDeg = 8;
  std::optional<float> view_heading_;
  lv_obj_t* credit_;  // OpenStreetMap credit, shown with the streets
  lv_obj_t* ridden_;
  lv_obj_t* ahead_;
  lv_obj_t* cue_dot_;
  lv_obj_t* rider_;
  std::vector<lv_point_precise_t> ridden_pts_, ahead_pts_;
  std::vector<lv_point_precise_t> rider_pts_;
};

// The whole route's profile, ridden part in the accent colour, with totals on top.
class ElevationView : public RouteView {
 public:
  ElevationView(lv_obj_t* parent, int w, int h);
  void update(const RideSnapshot& s, const Navigator* nav, const Palette& p, Units u) override;

 private:
  lv_obj_t* title_;
  lv_obj_t* totals_;
  std::unique_ptr<ProfileChart> chart_;
};

// The current or next climb, coloured by gradient per 100 m.
class ClimbView : public RouteView {
 public:
  ClimbView(lv_obj_t* parent, int w, int h);
  void update(const RideSnapshot& s, const Navigator* nav, const Palette& p, Units u) override;

 private:
  lv_obj_t* title_;
  lv_obj_t* detail_;
  std::unique_ptr<ProfileChart> chart_;
};

std::unique_ptr<RouteView> make_route_view(PageKind kind, lv_obj_t* parent, int w, int h);

}  // namespace hog
