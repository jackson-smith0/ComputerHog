#pragma once

#include <optional>

#include "core/ride/profile.hpp"
#include "core/util/time.hpp"

namespace hog {

// Ride clock: elapsed time from start to stop, and moving time that excludes manual and
// automatic pauses. Auto-pause backdates moving time to when the rider first slowed down.
class RideTimer {
 public:
  enum class State { kIdle, kRunning, kAutoPaused, kPaused, kStopped };

  explicit RideTimer(AutoPauseConfig cfg);

  void start(Millis now);
  void pause(Millis now);
  void resume(Millis now);
  void stop(Millis now);

  // Feed the current speed. An empty speed is "unknown" and never triggers auto-pause.
  void update(Millis now, std::optional<float> speed_mps);

  State state() const { return state_; }
  bool is_recording() const { return state_ == State::kRunning; }
  // Running, but below the auto-pause speed and waiting out the delay: these seconds become
  // paused time if auto-pause follows.
  bool slowing() const { return state_ == State::kRunning && below_since_ms_.has_value(); }
  Millis elapsed_ms(Millis now) const;
  Millis moving_ms(Millis now) const;

 private:
  void close_segment(Millis end);

  AutoPauseConfig cfg_;
  State state_ = State::kIdle;
  Millis start_ms_ = 0;
  Millis stop_ms_ = 0;
  Millis segment_start_ms_ = 0;
  Millis moving_accum_ms_ = 0;
  std::optional<Millis> below_since_ms_;
};

}  // namespace hog
