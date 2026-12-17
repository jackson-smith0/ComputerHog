#pragma once

#include <lvgl.h>

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/ride/snapshot.hpp"
#include "core/util/geo.hpp"
#include "ui/route_pages.hpp"
#include "ui/status_bar.hpp"
#include "ui/theme.hpp"

namespace hog {

struct RouteDetail {
  struct Stat {
    std::string value;  // "21.0"
    std::string unit;   // "km"
  };
  std::string name;
  std::vector<LatLon> line;   // the route, thinned for drawing
  std::optional<LatLon> you;  // the rider, when near enough to draw with the route
  std::array<Stat, 3> stats;  // distance, climbing, and one more (turns or est. time)
  std::vector<float> heights;           // elevation profile, one per column; empty for none
  std::vector<lv_color_t> colors;       // one per column, by gradient
  std::string no_profile = "No elevation in this route";
  std::string primary = "Navigate";     // or "Stop navigating"
};

// One saved route: a back arrow with its name, a drawing of the route (with a dashed line
// from the rider to the start when the rider is close), three numbers, the elevation profile
// and two buttons: the main one and Delete. Lap moves between the buttons, Start presses the
// selected one, a long Lap goes back. Tapping reports kPrimary, kDelete or kBack.
class RouteDetailScreen {
 public:
  static constexpr int kBack = -1;
  static constexpr int kPrimary = 0;
  static constexpr int kDelete = 1;

  RouteDetailScreen(RouteDetail detail, ThemeMode mode, const LocalTime* local);
  ~RouteDetailScreen();
  RouteDetailScreen(const RouteDetailScreen&) = delete;
  RouteDetailScreen& operator=(const RouteDetailScreen&) = delete;

  lv_obj_t* root() const { return root_; }
  void update(const RideSnapshot& s);
  StatusBar& status_bar() { return *status_; }
  void next();
  void select(int button);
  int selected() const { return selected_; }
  const RouteDetail& detail() const { return d_; }
  bool shows_you() const { return you_dot_ != nullptr; }
  void set_on_tap(std::function<void(int)> f) { on_tap_ = std::move(f); }

 private:
  void paint();
  static void on_clicked(lv_event_t* e);
  static void run_tap(void* self);

  RouteDetail d_;
  ThemeMode mode_;
  const LocalTime* local_;
  int selected_ = kPrimary;
  lv_obj_t* root_;
  std::unique_ptr<StatusBar> status_;
  lv_obj_t* back_;
  lv_obj_t* back_icon_;
  lv_obj_t* title_;
  lv_obj_t* preview_;
  lv_obj_t* route_line_;
  lv_obj_t* lead_line_ = nullptr;
  lv_obj_t* start_dot_ = nullptr;
  lv_obj_t* you_dot_ = nullptr;
  std::vector<lv_point_precise_t> route_pts_;
  std::array<lv_point_precise_t, 2> lead_pts_{};
  std::array<lv_obj_t*, 3> stat_box_{};
  std::array<lv_obj_t*, 3> stat_value_{};
  std::array<lv_obj_t*, 3> stat_unit_{};
  std::unique_ptr<ProfileChart> profile_;
  lv_obj_t* no_profile_;
  std::array<lv_obj_t*, 2> button_{};
  std::array<lv_obj_t*, 2> button_label_{};
  lv_obj_t* hint_;
  std::function<void(int)> on_tap_;
  int tapped_ = kBack;
  bool tap_queued_ = false;
};

}  // namespace hog
