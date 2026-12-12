#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "hal/storage.hpp"

namespace hog {

// One finished ride in rides/, as the phone page lists it.
struct RideEntry {
  std::string name;  // file name inside rides/, e.g. "2026-12-11-073000.fit"
  std::uint32_t size = 0;
  std::uint32_t crc = 0;
  std::int64_t start_utc = 0;
  double distance_m = 0;
  std::uint32_t moving_s = 0;
  bool synced = false;
};

// Reads a ride's size, CRC and session totals without holding the file in memory: the CRC is
// taken in chunks and only the last few kilobytes, where the session message sits, are parsed.
RideEntry describe_ride(Storage& st, std::string_view path);

// rides/index.json: every finished ride with whether it has reached Strava. The ride being
// recorded (current.fit) is never listed. Rides are described once and remembered.
class RideIndex {
 public:
  static constexpr const char* kPath = "rides/index.json";

  explicit RideIndex(Storage& st) : st_(st) {}

  // Loads the saved index, drops rides whose file is gone, describes rides not yet in it, and
  // saves if anything changed. Newest first.
  const std::vector<RideEntry>& refresh();
  const std::vector<RideEntry>& rides() const { return rides_; }
  // False if the ride is not listed.
  bool mark_synced(std::string_view name);
  std::size_t unsynced() const;
  std::string to_json() const;

 private:
  void load();
  bool save();

  Storage& st_;
  std::vector<RideEntry> rides_;
  bool loaded_ = false;
};

}  // namespace hog
