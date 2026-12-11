#pragma once

#include <optional>

#include "core/ride/inputs.hpp"

namespace hog {

// Ride distance and current speed. A fresh wheel sensor is preferred over GNSS; GNSS
// fixes are filtered for precision and for physically impossible jumps. GNSS fills in while the
// wheel sensor is silent; when it comes back with the revolutions from the gap, only what they
// cover beyond the GNSS distance is added, so a gap is counted once with or without GNSS.
class DistanceTracker {
 public:
  void on_gnss(const GnssFix& fix, bool recording);
  void on_wheel(const SpeedSample& s, bool recording);

  std::optional<float> speed_mps(Millis now) const;
  double distance_m() const { return distance_m_; }
  float max_speed_mps() const { return max_speed_mps_; }

 private:
  bool wheel_fresh(Millis now) const;

  double distance_m_ = 0;
  float max_speed_mps_ = 0;
  std::optional<GnssFix> prev_fix_;
  std::optional<float> gnss_speed_mps_;
  Millis gnss_speed_t_ = 0;
  int rejected_in_a_row_ = 0;
  std::optional<SpeedSample> last_wheel_;
  double gnss_while_stale_m_ = 0;  // GNSS distance added since the wheel went stale
};

}  // namespace hog
