#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "core/record/fit.hpp"
#include "core/ride/ride_engine.hpp"
#include "hal/storage.hpp"

namespace hog {

// Current UTC time from the host or device clock, if known. Used only when GNSS has not
// given the time (for example an indoor ride).
using UtcClock = std::optional<std::int64_t> (*)();

// "YYYY-MM-DD-HHMMSS.fit" for a ride starting at `unix_s` (UTC).
std::string fit_file_name(std::int64_t unix_s);

// Records the ride to rides/current.fit as it happens. Every 10 s the new messages are
// appended and synced, and rides/current.state is replaced with the totals needed to close
// the file, so a power cut loses at most the last 10 s. finish() closes the file and renames
// it after the ride's start time.
class Recorder {
 public:
  Recorder(Storage& storage, UtcClock host_utc);

  // Call once per second after RideEngine::tick (and after lap()). Opens the file on the
  // first tick of a ride.
  void on_tick(const RideEngine& engine, Millis now);
  // Call after RideEngine::stop. Returns the saved file's path. If saving fails the ride
  // stays in rides/current.fit and is recovered before the next ride starts.
  std::optional<std::string> finish(const RideEngine& engine, Millis now);
  // Deletes the ride in progress.
  void discard();
  // Closes a ride left open by a power cut or crash. Returns the saved file's path.
  std::optional<std::string> recover();
  bool active() const { return open_; }
  // Called with each ride's path and whole file right after it is saved (by finish or
  // recover), while the file is still in memory: the ride index describes it from these
  // bytes instead of reading the file back later.
  using SavedHook = std::function<void(std::string_view path, std::span<const std::uint8_t> file)>;
  void set_on_saved(SavedHook hook) { on_saved_ = std::move(hook); }

  static constexpr const char* kCurrentFit = "rides/current.fit";
  static constexpr const char* kCurrentState = "rides/current.state";
  // Names the file a ride is being saved as, while it is saved. If power is cut after that file
  // is written but before current.fit is removed, recover() finds it and does not save the
  // ride a second time.
  static constexpr const char* kSaving = "rides/current.saving";

 private:
  std::int64_t unix_at(Millis elapsed_ms) const { return anchor_ + elapsed_ms / 1000; }
  void open(const RideSnapshot& s);
  void write_new_laps(const RideEngine& e, bool include_session_end);
  void flush(const RideEngine& e);
  bool append_pending();
  void set_aside();
  std::optional<std::string> close_file(std::vector<std::uint8_t> file, std::int64_t start_unix_s);
  void reset();

  Storage& st_;
  UtcClock clock_;
  bool open_ = false;
  FitEncoder enc_;
  std::int64_t anchor_ = 0;
  std::size_t laps_written_ = 0;
  RideTimer::State prev_ = RideTimer::State::kIdle;
  std::int64_t last_record_s_ = -1;
  Millis last_sync_ = 0;
  std::size_t fit_bytes_ = 0;             // bytes of current.fit known to be whole messages
  std::vector<std::uint8_t> pending_;  // encoded but not yet appended (retried after a failure)
  SavedHook on_saved_;
};

}  // namespace hog
