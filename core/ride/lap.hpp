#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>

#include "core/util/time.hpp"

namespace hog {

// One finished lap. Timer time excludes paused time; elapsed time does not.
struct LapSummary {
  int index = 0;
  Millis start_elapsed_ms = 0;
  Millis elapsed_ms = 0;
  Millis timer_ms = 0;
  double distance_m = 0;
  std::optional<float> avg_speed_mps;
  std::optional<float> max_speed_mps;
  std::optional<int> avg_hr;
  std::optional<int> max_hr;
  std::optional<int> avg_cadence;
  std::optional<int> avg_power;
  std::optional<int> max_power;
  float ascent_m = 0;
  float descent_m = 0;
  bool session_end = false;  // closed by stopping the ride, not the Lap button
};

// Collects the current lap's per-second values. Only recording seconds count.
class LapAccumulator {
 public:
  void begin(Millis elapsed_ms, Millis moving_ms, double distance_m, float ascent_m, float descent_m);
  void add_second(std::optional<float> speed_mps, std::optional<int> bpm, std::optional<float> rpm,
                  std::optional<int> watts);

  Millis timer_ms(Millis moving_ms) const { return std::max<Millis>(0, moving_ms - start_moving_); }
  // Auto-pause back-dates moving time by its delay. A lap that began inside that window starts
  // where moving time now ends, so its timer never goes negative.
  void clamp_start(Millis moving_ms) { start_moving_ = std::min(start_moving_, moving_ms); }
  double distance_m(double total_m) const { return total_m - start_distance_; }
  std::optional<float> avg_speed_mps(Millis moving_ms, double total_m) const;
  std::optional<int> avg_power() const { return avg(power_sum_, power_n_); }
  std::optional<int> avg_hr() const { return avg(hr_sum_, hr_n_); }

  LapSummary close(int index, Millis elapsed_ms, Millis moving_ms, double distance_m,
                   float ascent_m, float descent_m, bool session_end) const;

 private:
  static std::optional<int> avg(double sum, std::int64_t n);

  Millis start_elapsed_ = 0, start_moving_ = 0;
  double start_distance_ = 0;
  float start_ascent_ = 0, start_descent_ = 0;
  std::optional<float> max_speed_;
  double hr_sum_ = 0, cad_sum_ = 0, power_sum_ = 0;
  std::int64_t hr_n_ = 0, cad_n_ = 0, power_n_ = 0;
  int max_hr_ = 0, max_power_ = 0;
};

}  // namespace hog
