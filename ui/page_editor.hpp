#pragma once

#include <lvgl.h>

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "core/ride/fields.hpp"
#include "core/ride/profile.hpp"
#include "core/ride/snapshot.hpp"
#include "core/util/local_time.hpp"
#include "hal/input.hpp"
#include "ui/layout.hpp"
#include "ui/pages_file.hpp"
#include "ui/theme.hpp"

namespace hog {

class EditPageView;
class FieldPickerView;
class ZoneStyleView;
class LayoutPickerView;

// Editing the rider's data pages on the device. Works on a copy of the page list; the app takes
// configs() back when the rider is done.
//
//  - The page view shows one page as it looks on the ride screen, each field outlined. Tapping
//    a field picks its metric; Layout, Hide (or Show) and + Screen sit below. A swipe moves to
//    the next or previous page, hidden ones included.
//  - The metric picker has the metric groups as round icons over a list of their metrics with
//    their values now. For a field with zones it also offers the zone colour.
//  - The zone colour page: Off, Bar, Number, Fill and (heart rate) Gauge, with "Use on all"
//    for every heart rate and power field.
//  - The layout page: the data layouts as small pictures, and deleting the page.
//
// Buttons work too: Lap moves the highlight (round to the first), Start chooses, a long Lap goes
// back (from the page view: done). Holds raw `this` in LVGL callbacks: not copyable or movable.
class PageEditor {
 public:
  enum class View { kPage, kPicker, kZoneStyle, kLayout };

  PageEditor(std::vector<PageConfig> configs, int index, ThemeMode mode, Units units,
             const LocalTime* local, const RideSnapshot& snapshot);
  ~PageEditor();
  PageEditor(const PageEditor&) = delete;
  PageEditor& operator=(const PageEditor&) = delete;

  // Called when the rider taps Done (or a long Lap on the page view). Runs after LVGL has
  // finished with the tap, so it may delete the editor.
  void set_on_done(std::function<void()> f) { on_done_ = std::move(f); }

  lv_obj_t* root() const;
  View view() const { return view_; }
  int index() const { return index_; }
  int slot() const { return slot_; }
  const std::vector<PageConfig>& configs() const { return configs_; }
  bool changed() const { return changed_; }
  void update(const RideSnapshot& s);

  // What the screens' taps and the buttons do, public for tests.
  void show_page(int index);
  void next_page();
  void prev_page();
  void open_field(int slot);
  void pick_field(FieldId id);
  void open_zone_style();
  // Sets the zone colour of the field being edited; with `everywhere`, of every heart rate and
  // power field on every page (the gauge only where it suits: heart rate).
  void pick_style(ZoneStyle style, bool everywhere);
  void open_layout();
  void pick_layout(std::string_view key);
  void toggle_visible();
  void add_page();
  void delete_page();
  // Back one step: from a picker to the page view, from the page view done.
  void back();
  void done();
  void handle(ButtonEvent e);

  // Whether the current page may be hidden (another page stays visible), a page may be added
  // (fewer than kMaxPages) or deleted (more than one), and its layout changed (a data page).
  bool can_hide() const;
  bool can_add() const;
  bool can_delete() const;
  bool can_change_layout() const;

  // Runs `f` after LVGL has finished with the current event (taps may rebuild screens).
  void post(std::function<void()> f);

 private:
  static void run_posted(void* self);
  void build();
  PageConfig& page() { return configs_[static_cast<std::size_t>(index_)]; }
  const PageConfig& page() const { return configs_[static_cast<std::size_t>(index_)]; }

  std::vector<PageConfig> configs_;
  int index_;
  int slot_ = 0;
  View view_ = View::kPage;
  ThemeMode mode_;
  Units units_;
  const LocalTime* local_;
  RideSnapshot snap_;
  bool changed_ = false;
  std::function<void()> on_done_;
  std::vector<std::function<void()>> posted_;
  bool post_queued_ = false;

  std::unique_ptr<EditPageView> page_view_;
  std::unique_ptr<FieldPickerView> picker_;
  std::unique_ptr<ZoneStyleView> style_view_;
  std::unique_ptr<LayoutPickerView> layout_view_;
};

// Settings > Zones: FTP and max heart rate with - and + buttons, and the zone bands they give.
// Lap moves between the four buttons, Start presses the one highlighted, a long Lap goes back.
class ZonesScreen {
 public:
  ZonesScreen(float ftp_w, int max_hr, const UserProfile& zones, ThemeMode mode);
  ~ZonesScreen();
  ZonesScreen(const ZonesScreen&) = delete;
  ZonesScreen& operator=(const ZonesScreen&) = delete;

  static constexpr int kMinFtp = 50, kMaxFtp = 600, kFtpStep = 5;
  static constexpr int kMinHr = 100, kMaxHr = 230;

  lv_obj_t* root() const { return root_; }
  int ftp_w() const { return ftp_; }
  int max_hr() const { return hr_; }
  // Called after the back arrow is tapped, after LVGL has finished with the tap.
  void set_on_back(std::function<void()> f) { on_back_ = std::move(f); }
  void step_ftp(int steps);
  void step_hr(int steps);
  void next();
  void press();  // the highlighted button
  int selected() const { return selected_; }

 private:
  static void on_event(lv_event_t* e);
  static void run_back(void* self);
  void paint();

  int ftp_;
  int hr_;
  UserProfile zones_;
  ThemeMode mode_;
  int selected_ = 1;  // FTP +
  lv_obj_t* root_;
  lv_obj_t* back_;
  lv_obj_t* back_icon_;
  lv_obj_t* title_;
  std::vector<lv_obj_t*> rows_, row_labels_, values_, buttons_, button_labels_;
  std::vector<lv_obj_t*> notes_;
  std::function<void()> on_back_;
  bool back_queued_ = false;
};

}  // namespace hog
