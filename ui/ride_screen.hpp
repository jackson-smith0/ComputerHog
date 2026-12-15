#pragma once

#include <lvgl.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/nav/prompter.hpp"
#include "core/ride/profile.hpp"
#include "core/ride/ride_engine.hpp"
#include "core/ride/snapshot.hpp"
#include "ui/field_view.hpp"
#include "ui/layout.hpp"
#include "ui/nav_banner.hpp"
#include "ui/route_pages.hpp"
#include "ui/status_bar.hpp"
#include "ui/theme.hpp"

namespace hog {

// The in-ride screen: status bar, one data page at a time, page dots and a state chip.
// Holds raw `this` in LVGL callbacks, so it is neither copyable nor movable.
class RideScreen {
 public:
  RideScreen(std::vector<PageLayout> pages, Units units, const LocalTime* local);
  ~RideScreen();
  RideScreen(const RideScreen&) = delete;
  RideScreen& operator=(const RideScreen&) = delete;

  lv_obj_t* root() const { return root_; }
  void set_theme(ThemeMode m);
  void next_page();
  void prev_page();
  int page_index() const { return page_; }
  int page_count() const { return static_cast<int>(pages_.size()); }
  PageKind page_kind() const;
  void update(const RideSnapshot& s);
  // The Wi-Fi icon in the status bar, shown while joined to a network.
  StatusBar& status_bar() { return *status_; }
  const StatusBar& status_bar() const { return *status_; }
  // Where route pages find the route being followed (the engine's navigator, read each time
  // they draw, so a route swapped in the engine never leaves a stale pointer here).
  void set_nav_source(const RideEngine* engine) { engine_ = engine; }
  // Called when a finger swipes down from the top of the screen (the status bar or just below).
  void set_on_pull_down(std::function<void()> f) { on_pull_down_ = std::move(f); }
  // Called with the page's index in the rider's page list (PageLayout::config_index, -1 for the
  // automatic MAP page and the default pages) when a finger rests on a page.
  void set_on_hold(std::function<void(int)> f) { on_hold_ = std::move(f); }
  // Replaces the rider's pages (after editing them on the device), staying on the page that
  // came from `keep_config` if it is still shown, else on the first.
  void set_pages(std::vector<PageLayout> pages, int keep_config = -1);
  // The current page's index in the rider's page list, or -1.
  int page_config_index() const;
  // Swipes down that start lower than this are ignored.
  static constexpr int kPullDownZoneH = 60;
  // With a route loaded and no map page among the rider's pages, a default MAP page is added
  // first and shown; it goes again when the route is unloaded.
  void set_route_loaded(bool loaded);
  // The current route page's message ("No route loaded"), empty when it draws the route or the
  // page is a data page.
  std::string route_view_message() const;
  // Route line points drawn on the current map page.
  std::size_t map_point_count() const;
  // A large overlay, for example "LAP 2" with the previous lap's time.
  void show_banner(const std::string& title, const std::string& value);
  void hide_banner();
  bool banner_visible() const;
  std::string banner_text() const;
  // A large alert when the ride pauses (yellow, pause bars) or resumes (green, play
  // triangle). The small chip in the status bar stays as the lasting sign.
  enum class StateAlert { kPaused, kAutoPaused, kResumed };
  void show_state_alert(StateAlert kind);
  void hide_state_alert();
  bool state_alert_visible() const;
  std::string state_alert_text() const;
  // The floating navigation banner, shown over whichever page is up.
  void show_nav(const NavPrompt& p, Units units);
  bool nav_visible() const;
  std::string nav_text() const;

 private:
  struct Page {
    lv_obj_t* container;
    PageKind kind;
    std::unique_ptr<RouteView> view;
    std::vector<std::unique_ptr<FieldView>> fields;
    std::vector<FieldId> ids;
    int config_index = -1;
  };

  void build_pages(const std::vector<PageLayout>& layouts);

  static void on_gesture(lv_event_t* e);
  static void on_pressed(lv_event_t* e);
  static void on_long_pressed(lv_event_t* e);
  static void draw_alert_icon(lv_event_t* e);
  void show_page(int index);
  void apply_chip(RideTimer::State state);
  void apply_theme_to_frame();
  std::function<void()> on_pull_down_;
  std::function<void(int)> on_hold_;
  static constexpr int kNoPress = 1000;
  int press_y_ = kNoPress;  // where the touch started, until its gesture

  std::vector<PageLayout> layouts_;  // the rider's pages
  bool auto_map_ = false;            // a default MAP page is shown before them
  bool route_loaded_ = false;
  Units units_;
  const LocalTime* local_;
  ThemeMode mode_ = ThemeMode::kDark;
  int page_ = 0;

  lv_obj_t* root_;
  std::unique_ptr<StatusBar> status_;
  lv_obj_t* pages_box_;
  std::vector<Page> pages_;
  std::unique_ptr<NavBanner> nav_;
  NavPrompt nav_prompt_;
  lv_obj_t* dots_;
  std::vector<lv_obj_t*> dot_objs_;
  lv_obj_t* chip_;
  lv_obj_t* banner_;
  lv_obj_t* banner_title_;
  lv_obj_t* banner_value_;
  lv_obj_t* alert_;
  lv_obj_t* alert_icon_;
  lv_obj_t* alert_label_;
  StateAlert alert_kind_ = StateAlert::kPaused;
  lv_color_t alert_ink_{};
  std::optional<RideTimer::State> chip_state_;
  RideSnapshot last_;
  const RideEngine* engine_ = nullptr;
};

}  // namespace hog
