#include "core/ride/distance.hpp"

#include <algorithm>

namespace hog {
namespace {
constexpr float kMaxHdop = 5.0f;
constexpr double kMaxPlausibleSpeedMps = 35.0;
constexpr int kReanchorAfterRejections = 5;
// Standing still, a GNSS position wanders a few metres (much more indoors), which would add
// distance and keep auto-pause from triggering. Below this Doppler speed, or for a step
// shorter than kMinStepM when the fix has no speed, the rider counts as stopped: no distance,
// speed 0, and the previous fix stays the anchor, so slow real movement is still counted once
// it shows.
constexpr float kStationaryMps = 0.5f;  // 1.8 km/h
constexpr double kMinStepM = 3.0;
}  // namespace

bool DistanceTracker::wheel_fresh(Millis now) const {
  return last_wheel_ && now - last_wheel_->t <= kStaleMs;
}

void DistanceTracker::on_gnss(const GnssFix& fix, bool recording) {
  if (!fix.valid || fix.hdop > kMaxHdop) return;
  if (!prev_fix_) {
    prev_fix_ = fix;
    if (fix.speed_mps) {
      gnss_speed_mps_ = fix.speed_mps;
      gnss_speed_t_ = fix.t;
    }
    return;
  }
  const double d = haversine_m(prev_fix_->pos, fix.pos);
  const double dt_s = static_cast<double>(fix.t - prev_fix_->t) / 1000.0;
  const bool plausible = dt_s > 0 && d / dt_s <= kMaxPlausibleSpeedMps;
  if (!plausible) {
    if (++rejected_in_a_row_ <= kReanchorAfterRejections) return;
    // The rider really moved (train, car, long tunnel): start again from here.
    rejected_in_a_row_ = 0;
    prev_fix_ = fix;
    gnss_speed_mps_ = fix.speed_mps;
    gnss_speed_t_ = fix.t;
    return;
  }
  rejected_in_a_row_ = 0;
  const float implied = static_cast<float>(d / dt_s);
  const bool speed_ok = fix.speed_mps && *fix.speed_mps >= 0 && *fix.speed_mps <= kMaxPlausibleSpeedMps;
  const bool stationary = speed_ok ? *fix.speed_mps < kStationaryMps : d < kMinStepM;
  if (stationary) {
    gnss_speed_mps_ = 0.0f;
    gnss_speed_t_ = fix.t;
    return;  // keep prev_fix_ as the anchor
  }
  gnss_speed_mps_ = speed_ok ? *fix.speed_mps : implied;
  gnss_speed_t_ = fix.t;
  if (recording && !wheel_fresh(fix.t)) {
    distance_m_ += d;
    gnss_while_stale_m_ += d;
    max_speed_mps_ = std::max(max_speed_mps_, *gnss_speed_mps_);
  }
  prev_fix_ = fix;
}

void DistanceTracker::on_wheel(const SpeedSample& s, bool recording) {
  last_wheel_ = s;
  const double filled = gnss_while_stale_m_;
  gnss_while_stale_m_ = 0;
  if (!recording) return;
  distance_m_ += std::max(0.0, static_cast<double>(s.distance_delta_m) - filled);
  max_speed_mps_ = std::max(max_speed_mps_, s.speed_mps);
}

std::optional<float> DistanceTracker::speed_mps(Millis now) const {
  if (wheel_fresh(now)) return last_wheel_->speed_mps;
  if (gnss_speed_mps_ && now - gnss_speed_t_ <= kStaleMs) return gnss_speed_mps_;
  return std::nullopt;
}

}  // namespace hog
