#pragma once

#include <cstdint>
#include <optional>

#include "core/ride/ride_timer.hpp"

namespace hog {

// Everything the UI may display, computed by RideEngine. Empty optionals mean "no data".
// Zones are 0-based (zone 1 = index 0).
struct RideSnapshot {
  RideTimer::State state = RideTimer::State::kIdle;
  Millis elapsed_ms = 0;
  Millis moving_ms = 0;

  std::optional<float> speed_mps;
  std::optional<float> avg_speed_mps;
  std::optional<float> max_speed_mps;
  double distance_m = 0;

  std::optional<float> altitude_m;
  std::optional<float> grade_pct;
  float ascent_m = 0;
  float descent_m = 0;

  std::optional<int> heart_rate;
  std::optional<int> avg_heart_rate;
  std::optional<int> max_heart_rate;
  std::optional<int> hr_zone;

  std::optional<int> power_3s;
  std::optional<int> power_10s;
  std::optional<int> power_instant;
  std::optional<int> avg_power;
  std::optional<int> max_power;
  std::optional<int> normalized_power;
  std::optional<int> power_zone;
  std::optional<float> intensity_factor;
  std::optional<float> tss;
  double kilojoules = 0;

  std::optional<float> cadence_rpm;
  std::optional<int> avg_cadence;
  std::optional<float> temperature_c;

  std::optional<std::int64_t> utc_s;
  bool gps_fix = false;
  bool hr_connected = false;
  bool power_connected = false;
  bool speed_connected = false;
  bool cadence_connected = false;
  std::optional<int> battery_pct;

  // Current lap (0 before the ride starts). Lap time is timer time, like the ride's moving time.
  int lap_number = 0;
  Millis lap_ms = 0;
  double lap_distance_m = 0;
  std::optional<float> lap_avg_speed_mps;
  std::optional<int> lap_avg_power;
  std::optional<int> lap_avg_heart_rate;
  std::optional<Millis> last_lap_ms;
};

}  // namespace hog
