#pragma once

#include <cstdint>
#include <optional>
#include <span>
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

// A file in rides/ that LIST shows and GET serves: printable ASCII without '/', '\' or '"', at
// most 64 bytes, not starting with '.', ending in ".fit". The ride being recorded (current.fit)
// and rides set aside because recovery could not read them (unrecovered-N.fit) are left out.
bool is_ride_file_name(std::string_view name);

// Reads a ride's size, CRC and session totals without holding the file in memory: the CRC is
// taken in chunks and only the last few kilobytes, where the session message sits, are parsed.
// Nothing if the size or any part of the file could not be read, so the ride is tried again.
std::optional<RideEntry> describe_ride(Storage& st, std::string_view path);
// The same for a ride already in memory, such as the file the recorder has just saved.
RideEntry describe_ride_bytes(std::string_view path, std::span<const std::uint8_t> file);

// rides/index.json: every finished ride with whether it has reached Strava. The ride being
// recorded (current.fit) is never listed. Rides are described once and remembered; the recorder
// adds each ride as it saves it (add), so refresh only reads rides that came another way.
// Not thread-safe: the recorder's save hook and the sync server must call it from one task.
class RideIndex {
 public:
  static constexpr const char* kPath = "rides/index.json";
  static constexpr const char* kNewPath = "rides/index.json.new";
  // Most bytes of ride files one refresh reads to describe rides it does not know yet. Rides past
  // the budget are described by the next refresh; pending() counts them.
  static constexpr std::size_t kDescribeBudget = 1024 * 1024;
  // Most rides LIST sends: every ride not on Strava yet first, then the newest synced ones.
  static constexpr std::size_t kListMax = 100;

  explicit RideIndex(Storage& st) : st_(st) {}

  // Loads the saved index, drops rides whose file is gone, describes rides not yet in it (or
  // whose size changed, for rides not synced yet) within the budget, and saves if anything
  // changed. Newest first.
  const std::vector<RideEntry>& refresh();
  const std::vector<RideEntry>& rides() const { return rides_; }
  // Adds or replaces a ride and saves.
  void add(RideEntry e);
  // The ride as GET sends it, without describing any other ride. A ride not described yet, or not
  // on Strava yet and changed in size since it was described, is described first. Nothing if
  // there is no such ride or its file cannot be read.
  std::optional<RideEntry> current(std::string_view name);
  // False if the ride is not listed.
  bool mark_synced(std::string_view name);
  std::size_t unsynced() const;
  // Rides found by the last refresh but not described yet.
  std::size_t pending() const { return pending_; }
  // Rides the last refresh could not read. Each is tried again once its size changes, or after a
  // restart, so one bad ride does not use up every refresh's budget.
  std::size_t unreadable() const { return unreadable_.size(); }
  // What LIST sends: at most kListMax rides, newest first, with "more" (synced rides left out),
  // "unlisted" (rides not on Strava yet left out) and "pending" (rides not described yet).
  std::string to_json() const;

 private:
  struct Unreadable {
    std::string name;
    std::optional<std::size_t> size;
  };
  void ensure_loaded();
  void load();
  bool save();
  void sort();

  Storage& st_;
  std::vector<RideEntry> rides_;
  std::vector<Unreadable> unreadable_;
  std::size_t pending_ = 0;
  bool loaded_ = false;
};

}  // namespace hog
