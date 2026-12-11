#include "core/ride/ride_timer.hpp"

#include <algorithm>

namespace hog {

RideTimer::RideTimer(AutoPauseConfig cfg) : cfg_(cfg) {}

void RideTimer::close_segment(Millis end) {
  moving_accum_ms_ += std::max<Millis>(0, end - segment_start_ms_);
}

void RideTimer::start(Millis now) {
  if (state_ != State::kIdle) return;
  state_ = State::kRunning;
  start_ms_ = now;
  segment_start_ms_ = now;
}

void RideTimer::pause(Millis now) {
  if (state_ == State::kRunning) {
    close_segment(now);
    state_ = State::kPaused;
  } else if (state_ == State::kAutoPaused) {
    state_ = State::kPaused;
  }
  below_since_ms_.reset();
}

void RideTimer::resume(Millis now) {
  if (state_ != State::kPaused) return;
  state_ = State::kRunning;
  segment_start_ms_ = now;
  below_since_ms_.reset();
}

void RideTimer::stop(Millis now) {
  if (state_ == State::kIdle || state_ == State::kStopped) return;
  if (state_ == State::kRunning) close_segment(now);
  state_ = State::kStopped;
  stop_ms_ = now;
}

void RideTimer::update(Millis now, std::optional<float> speed_mps) {
  if (!cfg_.enabled) return;
  if (state_ == State::kRunning) {
    if (!speed_mps) {
      below_since_ms_.reset();
      return;
    }
    if (*speed_mps < cfg_.pause_below_mps) {
      if (!below_since_ms_) below_since_ms_ = now;
      if (now - *below_since_ms_ >= cfg_.pause_delay_ms) {
        close_segment(*below_since_ms_);
        state_ = State::kAutoPaused;
        below_since_ms_.reset();
      }
    } else {
      below_since_ms_.reset();
    }
  } else if (state_ == State::kAutoPaused) {
    if (speed_mps && *speed_mps >= cfg_.resume_above_mps) {
      state_ = State::kRunning;
      segment_start_ms_ = now;
    }
  }
}

Millis RideTimer::elapsed_ms(Millis now) const {
  switch (state_) {
    case State::kIdle:
      return 0;
    case State::kStopped:
      return stop_ms_ - start_ms_;
    default:
      return now - start_ms_;
  }
}

Millis RideTimer::moving_ms(Millis now) const {
  if (state_ == State::kRunning) return moving_accum_ms_ + std::max<Millis>(0, now - segment_start_ms_);
  return moving_accum_ms_;
}

}  // namespace hog
