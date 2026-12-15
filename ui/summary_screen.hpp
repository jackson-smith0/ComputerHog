#pragma once

#include <lvgl.h>

#include <string>
#include <vector>

#include "core/ride/lap.hpp"
#include "core/ride/profile.hpp"
#include "core/ride/snapshot.hpp"
#include "ui/theme.hpp"

namespace hog {

// After a ride: totals in a grid, then a lap table. It scrolls by dragging or with Lap (from the
// end back to the top); Start closes it.
// A line above the hint says how the ride reaches Strava, and when it has.
class SummaryScreen {
 public:
  static constexpr const char* kUploadNote =
      "Open the ComputerHog page on your phone to upload to Strava";
  static constexpr const char* kUploadedNote = "Uploaded to Strava";
  // Saving failed: the ride stays in rides/current.fit and is saved before the next ride starts.
  static constexpr const char* kNotSavedNote = "Saving failed. The device tries again before your next ride";

  // Laps listed at most; the rest are counted in one line.
  static constexpr std::size_t kMaxLapRows = 40;
  SummaryScreen(const std::string& title, const std::string& subtitle, const RideSnapshot& totals,
                const std::vector<LapSummary>& laps, Units units, ThemeMode mode);
  ~SummaryScreen();
  SummaryScreen(const SummaryScreen&) = delete;
  SummaryScreen& operator=(const SummaryScreen&) = delete;

  lv_obj_t* root() const { return root_; }
  const std::string& title() const { return title_; }
  // Scrolls by about half a screen: +1 down, -1 up.
  void scroll(int direction);
  // Scrolls down half a screen, or back to the top from the end.
  void page_down();
  void set_note(const std::string& note);
  std::string note() const;

 private:
  std::string title_;
  lv_obj_t* root_;
  lv_obj_t* content_;
  lv_obj_t* note_ = nullptr;
};

// "Tue 14 Nov 2023, 22:13" in local time.
std::string format_ride_start(std::int64_t unix_s, const LocalTime& local);

}  // namespace hog
