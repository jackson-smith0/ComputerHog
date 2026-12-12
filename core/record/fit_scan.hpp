#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "core/record/fit.hpp"

namespace hog {

// What fit_scan() found in a FIT file written by FitEncoder (or a partial one).
struct FitScan {
  bool header_ok = false;
  bool complete = false;            // an activity message was found
  std::optional<std::uint32_t> time_created;  // from file_id: tells one ride's file from another
  std::size_t whole_end = 0;        // offset just past the last whole message
  std::vector<FitRecord> records;
  std::size_t records_before_last_lap = 0;  // records written before the last lap message
  int laps = 0, sessions = 0, activities = 0;
  int timer_starts = 0, timer_stops = 0;
  bool timer_running = false;       // the last timer event was a start
  std::optional<std::int64_t> first_timer_start_unix_s;
  double session_distance_m = 0;
  std::optional<std::int64_t> session_start_unix_s;
  double session_timer_s = 0;
};

// Walks the messages of a FIT file. Stops at the first incomplete or unknown message, so a
// file cut short by a power loss scans up to its last whole message. Also stops at a second
// file_id or at a record whose time does not move on: a tail of zeros (left by a power cut on
// some file systems) parses as a run of file_id messages.
FitScan fit_scan(std::span<const std::uint8_t> file);

}  // namespace hog
