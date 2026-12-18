#pragma once

#include <lvgl.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/ride/snapshot.hpp"
#include "core/util/geo.hpp"
#include "ui/status_bar.hpp"
#include "ui/theme.hpp"

namespace hog {

struct RouteListRow {
  std::string name;
  std::string detail;  // "21.0 km, 115 m", or "Can't read"
  std::string tag;     // on the right: "Following", "3.2 km away", or empty
  bool tag_ok = false; // drawn in green (the route being followed)
  std::vector<LatLon> outline;  // a small drawing of the route; none for an unreadable one
};

// The row above the routes that syncs Ride with GPS: what it does or did, a second line, and a
// progress bar while it runs.
struct RouteSyncRow {
  std::string title;           // "Sync Ride with GPS", "Syncing...", "Synced: 2 new"
  std::string sub;             // "Last synced today 7:02 AM", "Route 3 of 12, Cape Ann"
  int progress_pct = -1;       // 0-100 draws the bar; -1 none
};

// The saved routes: a back arrow with the title, how they are sorted, and one row per route
// with its outline, distance and climbing, and how far away it starts. Tapping a row chooses
// it, tapping the title goes back. With the buttons Lap moves down (round to the top), Start
// chooses and a long Lap goes back. With a sync row, it comes first: tapping it (or Start on it)
// gives kSync, holding it (or a long Start on it) kSyncHold.
class RouteListScreen {
 public:
  static constexpr int kBack = -1;
  static constexpr int kSync = -2;
  static constexpr int kSyncHold = -3;

  // `initial` is a route's index, or kSync for the sync row.
  RouteListScreen(std::vector<RouteListRow> rows, std::string count, std::string order,
                  std::string empty, ThemeMode mode, const LocalTime* local, int initial = 0,
                  std::optional<RouteSyncRow> sync = std::nullopt);
  ~RouteListScreen();
  RouteListScreen(const RouteListScreen&) = delete;
  RouteListScreen& operator=(const RouteListScreen&) = delete;

  lv_obj_t* root() const { return root_; }
  void update(const RideSnapshot& s);
  StatusBar& status_bar() { return *status_; }
  void next();
  // A route's index, or kSync.
  void select(int row);
  int selected() const { return selected_; }
  bool has_sync() const { return sync_.has_value(); }
  const RouteSyncRow& sync_row() const { return *sync_; }
  // Redraws the sync row (no-op without one).
  void set_sync(const RouteSyncRow& r);
  int row_count() const { return static_cast<int>(rows_.size()); }
  const RouteListRow& row(int i) const { return rows_[static_cast<std::size_t>(i)]; }
  const std::string& count_text() const { return count_; }
  const std::string& order_text() const { return order_; }
  // Called with the row tapped, or kBack; after LVGL has finished with the tap.
  void set_on_tap(std::function<void(int)> f) { on_tap_ = std::move(f); }

 private:
  struct RowObjs {
    lv_obj_t* box;
    lv_obj_t* thumb;
    lv_obj_t* line;
    lv_obj_t* name;
    lv_obj_t* detail;
    lv_obj_t* tag;
    std::vector<lv_point_precise_t> pts;
  };
  void paint();
  void paint_sync();
  int first_item() const { return sync_ ? kSync : 0; }
  static void on_clicked(lv_event_t* e);
  static void run_tap(void* self);

  ThemeMode mode_;
  const LocalTime* local_;
  int selected_ = 0;  // a route's index, or kSync
  std::vector<RouteListRow> rows_;
  std::string count_, order_;
  lv_obj_t* root_;
  std::unique_ptr<StatusBar> status_;
  lv_obj_t* back_;
  lv_obj_t* back_icon_;
  lv_obj_t* title_;
  lv_obj_t* count_label_;
  lv_obj_t* order_label_;
  lv_obj_t* empty_label_;
  lv_obj_t* list_;
  lv_obj_t* hint_;
  std::vector<std::unique_ptr<RowObjs>> objs_;
  std::optional<RouteSyncRow> sync_;
  lv_obj_t* sync_box_ = nullptr;
  lv_obj_t* sync_icon_ = nullptr;
  lv_obj_t* sync_title_ = nullptr;
  lv_obj_t* sync_sub_ = nullptr;
  lv_obj_t* sync_track_ = nullptr;
  lv_obj_t* sync_bar_ = nullptr;
  std::function<void(int)> on_tap_;
  int tapped_ = kBack;
  bool tap_queued_ = false;
};

// `pts` fitted into a w x h box with `pad` pixels round it, north up, keeping the shape.
std::vector<lv_point_precise_t> fit_outline(const std::vector<LatLon>& pts, int w, int h, int pad);

}  // namespace hog
