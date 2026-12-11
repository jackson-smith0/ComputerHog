#pragma once

#include <array>

#include "core/util/time.hpp"

namespace hog {

enum class Units { kMetric, kImperial };

struct AutoPauseConfig {
  bool enabled = true;
  float pause_below_mps = 1.0f;
  float resume_above_mps = 1.5f;
  Millis pause_delay_ms = 3000;
};

struct UserProfile {
  float ftp_w = 250;
  int max_hr = 190;
  float wheel_circumference_m = 2.105f;
  Units units = Units::kMetric;
  AutoPauseConfig auto_pause{};
  // Upper bound of each zone as a percentage of max HR (zones 1-4; zone 5 is above).
  std::array<int, 4> hr_zone_upper_pct{60, 70, 80, 90};
  // Upper bound of each zone as a percentage of FTP (zones 1-6; zone 7 is above).
  std::array<int, 6> power_zone_upper_pct{55, 75, 90, 105, 120, 150};
};

}  // namespace hog
