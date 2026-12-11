#include "core/ride/elevation.hpp"

#include <algorithm>
#include <cmath>

namespace hog {
namespace {
constexpr float kAlpha = 0.2f;
constexpr float kHysteresisM = 2.0f;
constexpr float kCalibrationHdop = 2.0f;
constexpr int kCalibrationFixes = 10;
constexpr double kGradeWindowM = 50.0;
constexpr float kMaxGradePct = 30.0f;
// Pressures outside this range are failed reads (0 Pa would read as about 44 km), not weather.
constexpr float kMinPressurePa = 30000.0f;
constexpr float kMaxPressurePa = 110000.0f;
}  // namespace

float ElevationTracker::pressure_to_altitude_m(float pressure_pa, float sea_level_pa) {
  return 44330.0f * (1.0f - std::pow(pressure_pa / sea_level_pa, 1.0f / 5.255f));
}

bool ElevationTracker::baro_active(Millis now) const {
  return last_baro_ && now - last_baro_->t <= kStaleMs && (calibrated_ || !seen_gnss_alt_);
}

void ElevationTracker::snap_to(float alt, Source source) {
  source_ = source;
  smoothed_ = alt;
  // Only re-seat an anchor that exists: the first altitude of the ride seeds it in on_distance.
  if (anchor_) anchor_ = alt;
  history_.clear();
  grade_.reset();
}

void ElevationTracker::feed_altitude(float alt, Source source) {
  if (!smoothed_ || source != source_) {
    snap_to(alt, source);
    return;
  }
  smoothed_ = *smoothed_ + kAlpha * (alt - *smoothed_);
}

void ElevationTracker::try_calibrate() {
  if (calibrated_ || calib_count_ < kCalibrationFixes || !last_baro_) return;
  const double target = calib_sum_ / calib_count_;
  // Invert the barometric formula so the current pressure reads as the GNSS altitude.
  sea_level_pa_ = static_cast<float>(last_baro_->pressure_pa /
                                     std::pow(1.0 - target / 44330.0, 5.255));
  calibrated_ = true;
  // Jump straight to the calibrated altitude without counting the jump as climbing.
  snap_to(pressure_to_altitude_m(last_baro_->pressure_pa, sea_level_pa_), Source::kBaro);
}

void ElevationTracker::on_gnss(const GnssFix& fix) {
  if (!fix.valid || fix.hdop > 5.0f || !fix.alt_m) return;
  seen_gnss_alt_ = true;
  if (!calibrated_ && fix.hdop <= kCalibrationHdop && calib_count_ < kCalibrationFixes) {
    ++calib_count_;
    calib_sum_ += *fix.alt_m;
    try_calibrate();
  }
  if (baro_active(fix.t)) return;
  feed_altitude(*fix.alt_m, Source::kGnss);
}

void ElevationTracker::on_baro(const BaroSample& s) {
  if (!(s.pressure_pa >= kMinPressurePa && s.pressure_pa <= kMaxPressurePa)) return;
  last_baro_ = s;
  try_calibrate();
  if (!baro_active(s.t)) return;
  feed_altitude(pressure_to_altitude_m(s.pressure_pa, sea_level_pa_), Source::kBaro);
}

void ElevationTracker::on_distance(double distance_m, bool recording) {
  if (!smoothed_) return;
  const float alt = *smoothed_;

  if (!anchor_ || !recording) {
    anchor_ = alt;
  } else if (alt >= *anchor_ + kHysteresisM) {
    ascent_m_ += alt - *anchor_;
    anchor_ = alt;
  } else if (alt <= *anchor_ - kHysteresisM) {
    descent_m_ += *anchor_ - alt;
    anchor_ = alt;
  }

  if (history_.empty() || distance_m - history_.back().first >= 1.0) {
    history_.emplace_back(distance_m, alt);
  }
  while (history_.size() > 2 && history_[1].first <= distance_m - kGradeWindowM) {
    history_.pop_front();
  }
  if (history_.size() < 2 || distance_m - history_.front().first < kGradeWindowM) {
    grade_.reset();
    return;
  }
  // history_.front() is the newest sample at or before distance_m - 50 m.
  const double run = distance_m - history_.front().first;
  const float grade = static_cast<float>((alt - history_.front().second) / run * 100.0);
  grade_ = std::clamp(grade, -kMaxGradePct, kMaxGradePct);
}

}  // namespace hog
