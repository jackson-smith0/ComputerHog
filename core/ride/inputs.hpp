#pragma once

#include <cstdint>
#include <optional>

#include "core/util/geo.hpp"
#include "core/util/time.hpp"

namespace hog {

struct GnssFix {
  Millis t = 0;
  bool valid = false;
  LatLon pos{0, 0};
  std::optional<float> alt_m;
  std::optional<float> speed_mps;
  std::optional<float> course_deg;
  float hdop = 99.f;
  int sats = 0;
  std::optional<std::int64_t> utc_s;
};

struct BaroSample {
  Millis t = 0;
  float pressure_pa = 0;
  std::optional<float> temp_c;
};

// A bpm of 0 or less (strap without skin contact) is ignored. Do not pass samples whose BLE
// contact flag is false.
struct HeartRateSample {
  Millis t = 0;
  int bpm = 0;
};

struct PowerSample {
  Millis t = 0;
  int watts = 0;
  std::optional<float> cadence_rpm;
};

// From a wheel speed sensor.
struct SpeedSample {
  Millis t = 0;
  float speed_mps = 0;
  float distance_delta_m = 0;
};

struct CadenceSample {
  Millis t = 0;
  float rpm = 0;
};

}  // namespace hog
