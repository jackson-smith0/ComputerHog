#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "core/nav/course.hpp"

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
  // Where the heart rate sits on the zone gauge, 0 to 1: zones 1-5 take equal fifths, from
  // 50 % of max (left end) to max (right end).
  std::optional<float> hr_gauge;

  std::optional<int> power_3s;
  std::optional<int> power_10s;
  std::optional<int> power_instant;
  std::optional<int> avg_power;
  std::optional<int> max_power;
  std::optional<int> normalized_power;
  std::optional<int> power_zone;  // of power_3s
  std::optional<int> power_10s_zone;
  std::optional<int> power_instant_zone;
  std::optional<float> intensity_factor;
  std::optional<float> tss;
  double kilojoules = 0;

  std::optional<float> cadence_rpm;
  std::optional<int> avg_cadence;
  std::optional<float> temperature_c;

  std::optional<std::int64_t> utc_s;
  // The two clocks behind utc_s: GNSS time, and the unit's own clock before any adjustment.
  std::optional<std::int64_t> gps_utc_s;
  std::optional<std::int64_t> unit_utc_s;
  bool gps_fix = false;
  bool hr_connected = false;
  bool power_connected = false;
  bool speed_connected = false;
  bool cadence_connected = false;
  std::optional<int> battery_pct;
  bool charging = false;  // a charger is connected

  // Current lap (0 before the ride starts). Lap time is timer time, like the ride's moving time.
  int lap_number = 0;
  Millis lap_ms = 0;
  double lap_distance_m = 0;
  std::optional<float> lap_avg_speed_mps;
  std::optional<int> lap_avg_power;
  std::optional<int> lap_avg_heart_rate;
  std::optional<Millis> last_lap_ms;

  // Navigation (all empty or false without a route).
  bool nav_active = false;
  double route_along_m = 0;
  std::optional<double> route_remaining_m;
  std::optional<float> route_ascent_remaining_m;
  std::optional<double> turn_distance_m;  // to the next cue; negative just after passing it
  std::optional<CueKind> next_cue;
  std::string next_cue_note;
  std::optional<CueKind> cue_after;
  std::optional<double> cue_after_gap_m;  // set when the cue after is within 100 m of the next
  bool off_course = false;
  bool wrong_way = false;
  double off_route_m = 0;
  std::optional<float> bearing_to_route_deg;
  std::optional<float> heading_deg;
  std::optional<LatLon> rider_pos;  // the last fix the route tracker used
  std::optional<std::int64_t> eta_utc_s;
  std::optional<double> climb_remaining_m;
  std::optional<float> climb_ascent_left_m;
  bool route_finished = false;
};

}  // namespace hog
