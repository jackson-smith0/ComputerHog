#pragma once

#include <deque>
#include <optional>
#include <utility>

#include "core/ride/inputs.hpp"

namespace hog {

// Altitude from the barometer (once calibrated against GNSS) or from GNSS, smoothed, with
// hysteresis-filtered ascent/descent and grade over the last 50 m of distance.
class ElevationTracker {
 public:
  void on_gnss(const GnssFix& fix);
  void on_baro(const BaroSample& s);
  // Call once per engine tick with the current total ride distance.
  void on_distance(double distance_m, bool recording);

  std::optional<float> altitude_m() const { return smoothed_; }
  float ascent_m() const { return ascent_m_; }
  float descent_m() const { return descent_m_; }
  std::optional<float> grade_pct() const { return grade_; }

  static float pressure_to_altitude_m(float pressure_pa, float sea_level_pa);

 private:
  enum class Source { kNone, kBaro, kGnss };
  // Smooths `alt` into the altitude. When `source` differs from the last one, jumps straight to
  // `alt` and shifts the ascent anchor and grade history by the same step, so the offset between
  // barometer and GNSS is never counted as climbing, and climbing not yet counted is kept.
  void feed_altitude(float alt, Source source);
  void shift_to(float alt, Source source);
  void try_calibrate();
  bool baro_active(Millis now) const;

  std::optional<BaroSample> last_baro_;
  float sea_level_pa_ = 101325.f;
  bool calibrated_ = false;
  bool seen_gnss_alt_ = false;
  int calib_count_ = 0;
  double calib_sum_ = 0;
  // GNSS altitude minus the calibrated barometer's, followed slowly while both are live. During
  // a barometer dropout GNSS minus this keeps the altitude on the barometer's reference.
  std::optional<float> gnss_minus_baro_;

  Source source_ = Source::kNone;
  std::optional<float> smoothed_;
  std::optional<float> anchor_;
  float ascent_m_ = 0;
  float descent_m_ = 0;

  std::deque<std::pair<double, float>> history_;  // (distance, altitude)
  std::optional<float> grade_;
};

}  // namespace hog
