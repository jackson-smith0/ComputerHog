#pragma once

#include <lvgl.h>

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/nav/prompter.hpp"
#include "core/ride/profile.hpp"
#include "core/ride/snapshot.hpp"
#include "ui/field_view.hpp"
#include "ui/layout.hpp"
#include "ui/nav_banner.hpp"
#include "ui/status_bar.hpp"
#include "ui/theme.hpp"

namespace hog {

// The in-ride screen: status bar, one data page at a time, page dots and a state chip.
// Holds raw `this` in LVGL callbacks, so it is neither copyable nor movable.
class RideScreen {
 public:
  RideScreen(std::vector<PageLayout> pages, Units units, int utc_offset_min);
  ~RideScreen();
  RideScreen(const RideScreen&) = delete;
  RideScreen& operator=(const RideScreen&) = delete;

  lv_obj_t* root() const { return root_; }
  void set_theme(ThemeMode m);
  void next_page();
  void prev_page();
  int page_index() const { return page_; }
  void update(const RideSnapshot& s);
  // A large overlay, for example "LAP 2" with the previous lap's time.
  void show_banner(const std::string& title, const std::string& value);
  void hide_banner();
  bool banner_visible() const;
  std::string banner_text() const;
  // The floating navigation banner, shown over whichever page is up.
  void show_nav(const NavPrompt& p, Units units);
  bool nav_visible() const;
  std::string nav_text() const;

 private:
  struct Page {
    lv_obj_t* container;
    std::vector<std::unique_ptr<FieldView>> fields;
    std::vector<FieldId> ids;
  };

  static void on_gesture(lv_event_t* e);
  void show_page(int index);
  void apply_chip(RideTimer::State state);
  void apply_theme_to_frame();

  std::vector<PageLayout> layouts_;
  Units units_;
  int utc_offset_min_;
  ThemeMode mode_ = ThemeMode::kDark;
  int page_ = 0;

  lv_obj_t* root_;
  std::unique_ptr<StatusBar> status_;
  std::vector<Page> pages_;
  std::unique_ptr<NavBanner> nav_;
  NavPrompt nav_prompt_;
  lv_obj_t* dots_;
  std::vector<lv_obj_t*> dot_objs_;
  lv_obj_t* chip_;
  lv_obj_t* banner_;
  lv_obj_t* banner_title_;
  lv_obj_t* banner_value_;
  std::optional<RideTimer::State> chip_state_;
  RideSnapshot last_;
};

}  // namespace hog
