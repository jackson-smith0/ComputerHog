#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "core/util/time.hpp"

namespace hog {

// Heart Rate Measurement, characteristic 0x2A37.
struct HeartRateMeasurement {
  int bpm = 0;
  std::optional<bool> contact;  // empty when the strap does not report contact
  std::vector<float> rr_s;      // RR intervals in seconds
};
std::optional<HeartRateMeasurement> parse_heart_rate(std::span<const std::uint8_t> data);

// Tracks one cumulative revolution counter plus its event time, as used by CSC and
// Cycling Power. Handles wraparound and reports zero after 3 s without new revolutions.
class RevolutionTracker {
 public:
  // Returns revolutions per second, or empty while priming or for implausible data.
  // `revs_delta_out` receives the revolution count added by this packet.
  std::optional<float> update(std::uint32_t revs, std::uint16_t event_time, std::uint32_t revs_mask,
                              float time_unit_s, Millis now, float max_rps,
                              std::uint32_t* revs_delta_out);

 private:
  bool primed_ = false;
  std::uint32_t revs_ = 0;
  std::uint16_t time_ = 0;
  Millis last_change_ = 0;
  Millis last_packet_ = 0;
  std::optional<float> last_rps_;
};

// Cycling Speed and Cadence Measurement, characteristic 0x2A5B.
struct CscReading {
  std::optional<float> speed_mps;
  float distance_delta_m = 0;
  std::optional<float> cadence_rpm;
};
class CscDecoder {
 public:
  std::optional<CscReading> feed(std::span<const std::uint8_t> data, Millis now,
                                 float wheel_circumference_m);

 private:
  RevolutionTracker wheel_;
  RevolutionTracker crank_;
};

// Cycling Power Measurement, characteristic 0x2A63.
struct PowerReading {
  int watts = 0;
  std::optional<float> cadence_rpm;
};
class PowerDecoder {
 public:
  std::optional<PowerReading> feed(std::span<const std::uint8_t> data, Millis now);

 private:
  RevolutionTracker crank_;
};

// Battery Level, characteristic 0x2A19.
std::optional<int> parse_battery_level(std::span<const std::uint8_t> data);

}  // namespace hog
