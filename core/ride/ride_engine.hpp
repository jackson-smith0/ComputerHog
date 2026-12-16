#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "core/nav/navigator.hpp"
#include "core/ride/distance.hpp"
#include "core/ride/elevation.hpp"
#include "core/ride/inputs.hpp"
#include "core/ride/lap.hpp"
#include "core/ride/profile.hpp"
#include "core/ride/ride_timer.hpp"
#include "core/ride/snapshot.hpp"
#include "core/ride/stats.hpp"

namespace hog {

// Turns raw GNSS and sensor input into ride metrics. Feed inputs as they arrive and call
// tick() once per second; read the result from snapshot().
class RideEngine {
 public:
  explicit RideEngine(UserProfile profile);

  void on_gnss(const GnssFix& fix);
  void on_baro(const BaroSample& s);
  void on_heart_rate(const HeartRateSample& s);
  void on_power(const PowerSample& s);
  void on_speed(const SpeedSample& s);
  void on_cadence(const CadenceSample& s);
  void set_battery_pct(std::optional<int> pct) { battery_pct_ = pct; }
  void set_charging(bool charging) { charging_ = charging; }
  // A UTC time from a clock other than GNSS (the unit's RTC), read at `at`. The snapshot's
  // clock uses it until the first GNSS time arrives, which always wins.
  void set_clock(std::int64_t utc_s, Millis at) { clock_ref_ = ClockRef{utc_s, at}; }
  // Seconds added to the unit's clock, set by hand or learnt from GNSS time, so the clock is
  // right before the first fix. Without a unit clock it is added to GNSS time in manual mode.
  void set_clock_adjust(std::int64_t s) { clock_adjust_s_ = s; }
  // Automatic time (the default): GNSS time wins once there is any. Off: the time set by hand.
  void set_gps_time(bool on) { gps_time_ = on; }
  // Starts following a route, or stops with nullopt. Kept across reset().
  void set_route(std::optional<Course> c);
  const Navigator* navigator() const { return nav_.get(); }

  void start(Millis now);
  void pause(Millis now);
  void resume(Millis now);
  void stop(Millis now);
  // Closes the current lap and starts the next. Ignored unless a ride is in progress.
  void lap(Millis now);
  // Back to a fresh idle ride. Keeps the profile and the latest sensor readings.
  void reset();

  void tick(Millis now);

  const RideSnapshot& snapshot() const { return snap_; }
  const UserProfile& profile() const { return profile_; }
  // FTP and max heart rate, set on the device (Settings > Zones). Used from the next tick.
  void set_zones(float ftp_w, int max_hr) {
    profile_.ftp_w = ftp_w;
    profile_.max_hr = max_hr;
  }
  // Closed laps, oldest first. stop() closes the last one.
  const std::vector<LapSummary>& laps() const { return laps_; }
  // The lap in progress, summarized as if it ended now (marked as the session's last lap).
  LapSummary current_lap() const;
  // Latest valid GNSS fix, for the recorder.
  const std::optional<GnssFix>& last_fix() const { return last_fix_; }

 private:
  template <typename T>
  bool fresh(const std::optional<T>& s, Millis now) const {
    return s && now - s->t <= kStaleMs;
  }
  void rebuild(Millis now);
  void close_lap(Millis now, bool session_end);
  // Adds the held seconds to the ride and lap totals (the rider did not stop after all).
  void commit_held();

  UserProfile profile_;
  RideTimer timer_;
  DistanceTracker distance_;
  ElevationTracker elevation_;
  PowerStats power_;
  HeartRateStats hr_;
  CadenceStats cadence_;

  std::optional<GnssFix> last_fix_;
  void follow_free(const GnssFix& fix);
  std::optional<LatLon> free_pos_;
  std::optional<LatLon> heading_from_;
  std::optional<float> free_heading_;
  std::optional<GnssFix> last_utc_fix_;
  std::optional<BaroSample> last_baro_;
  std::optional<HeartRateSample> last_hr_;
  std::optional<PowerSample> last_power_;
  std::optional<SpeedSample> last_speed_;
  std::optional<CadenceSample> last_cadence_;
  std::optional<int> battery_pct_;
  bool charging_ = false;
  struct ClockRef {
    std::int64_t utc_s;
    Millis at;
  };
  std::optional<ClockRef> clock_ref_;
  std::int64_t clock_adjust_s_ = 0;
  bool gps_time_ = true;

  LapAccumulator lap_;
  std::vector<LapSummary> laps_;

  // Seconds ridden below the auto-pause speed while its delay runs. Auto-pause backdates
  // moving time to their start, so they are kept out of the averages, TSS and lap until it is
  // known whether the rider stopped: then they are dropped, or added if the rider sped up.
  struct HeldSecond {
    std::optional<int> watts;
    std::optional<int> bpm;
    std::optional<float> rpm;
    std::optional<float> speed_mps;
  };
  std::vector<HeldSecond> held_;

  RideSnapshot snap_;
  std::unique_ptr<Navigator> nav_;
};

}  // namespace hog
