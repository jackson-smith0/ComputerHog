#include "core/ride/fields.hpp"

#include <cmath>
#include <cstdio>
#include <utility>

namespace hog {
namespace {

constexpr float kMpsToKmh = 3.6f;
constexpr float kMpsToMph = 2.2369363f;
constexpr double kMetersPerMile = 1609.344;
constexpr float kFeetPerMeter = 3.2808399f;
const char* const kNone = "--";

std::string fmt(const char* f, double v) {
  char buf[32];
  std::snprintf(buf, sizeof buf, f, v);
  return buf;
}

std::string int_or_none(const std::optional<int>& v) {
  return v ? std::to_string(*v) : kNone;
}

std::string speed_value(const std::optional<float>& mps, Units u) {
  if (!mps) return kNone;
  return fmt("%.1f", *mps * (u == Units::kMetric ? kMpsToKmh : kMpsToMph));
}

std::string length_value(const std::optional<float>& m, Units u) {
  if (!m) return kNone;
  const double v = u == Units::kMetric ? *m : *m * kFeetPerMeter;
  return fmt("%.0f", v);
}

const char* speed_unit(Units u) { return u == Units::kMetric ? "km/h" : "mph"; }
const char* length_unit(Units u) { return u == Units::kMetric ? "m" : "ft"; }

// Short distances: metres to the nearest 10 below 1 km, then km; feet to the nearest 10
// below 0.1 mi, then miles. Negative (just past a turn) shows 0.
FormattedField short_distance(const char* label, const std::optional<double>& m, Units u) {
  FormattedField f;
  f.label = label;
  if (!m) {
    f.value = kNone;
    f.unit = u == Units::kMetric ? "m" : "ft";
    return f;
  }
  const double d = *m < 0 ? 0 : *m;
  if (u == Units::kMetric) {
    if (d < 995) {
      f.value = fmt("%.0f", std::round(d / 10) * 10);
      f.unit = "m";
    } else {
      f.value = fmt(d < 99950 ? "%.1f" : "%.0f", d / 1000);
      f.unit = "km";
    }
  } else {
    const double mi = d / kMetersPerMile;
    if (mi < 0.1) {
      f.value = fmt("%.0f", std::round(d * kFeetPerMeter / 10) * 10);
      f.unit = "ft";
    } else {
      f.value = fmt(mi < 10 ? "%.2f" : "%.1f", mi);
      f.unit = "mi";
    }
  }
  return f;
}

std::string clock_value(const std::optional<std::int64_t>& utc_s, const LocalTime& local) {
  if (!utc_s) return kNone;
  return local.clock(*utc_s);
}

FormattedField make(std::string label, std::string value, std::string unit) {
  FormattedField f;
  f.label = std::move(label);
  f.value = std::move(value);
  f.unit = std::move(unit);
  return f;
}

}  // namespace

std::string format_duration(Millis ms) {
  const long long total = ms > 0 ? ms / 1000 : 0;
  const long long h = total / 3600, m = (total / 60) % 60, s = total % 60;
  char buf[32];
  if (h > 0) {
    std::snprintf(buf, sizeof buf, "%lld:%02lld:%02lld", h, m, s);
  } else {
    std::snprintf(buf, sizeof buf, "%lld:%02lld", m, s);
  }
  return buf;
}

FormattedField format_short_distance(double m, Units units) { return short_distance("", m, units); }

ZoneKind field_zone_kind(FieldId id) {
  switch (id) {
    case FieldId::kHeartRate: return ZoneKind::kHeartRate;
    case FieldId::kPower3s:
    case FieldId::kPower10s:
    case FieldId::kPower: return ZoneKind::kPower;
    default: return ZoneKind::kNone;
  }
}

FormattedField format_field(FieldId id, const RideSnapshot& s, Units u, const LocalTime& local) {
  FormattedField f;
  auto power = [&](const char* label, const std::optional<int>& v) {
    f.label = label;
    f.value = int_or_none(v);
    f.unit = "W";
  };
  switch (id) {
    case FieldId::kSpeed:
      f = make("SPEED", speed_value(s.speed_mps, u), speed_unit(u));
      break;
    case FieldId::kAvgSpeed:
      f = make("AVG SPD", speed_value(s.avg_speed_mps, u), speed_unit(u));
      break;
    case FieldId::kMaxSpeed:
      f = make("MAX SPD", speed_value(s.max_speed_mps, u), speed_unit(u));
      break;
    case FieldId::kDistance: {
      const double d = u == Units::kMetric ? s.distance_m / 1000.0 : s.distance_m / kMetersPerMile;
      f = make("DIST", fmt(d < 100.0 ? "%.2f" : "%.1f", d), u == Units::kMetric ? "km" : "mi");
      break;
    }
    case FieldId::kMovingTime:
      f = make("TIME", format_duration(s.moving_ms), "");
      break;
    case FieldId::kElapsedTime:
      f = make("ELAPSED", format_duration(s.elapsed_ms), "");
      break;
    case FieldId::kTimeOfDay:
      f = make("CLOCK", clock_value(s.utc_s, local), "");
      break;
    case FieldId::kAltitude:
      f = make("ALT", length_value(s.altitude_m, u), length_unit(u));
      break;
    case FieldId::kAscent:
      f = make("ASCENT", length_value(s.ascent_m, u), length_unit(u));
      break;
    case FieldId::kDescent:
      f = make("DESCENT", length_value(s.descent_m, u), length_unit(u));
      break;
    case FieldId::kGrade:
      f = make("GRADE", s.grade_pct ? fmt("%.1f", *s.grade_pct) : kNone, "%");
      if (f.value == "-0.0") f.value = "0.0";
      break;
    case FieldId::kHeartRate:
      f = make("HR", int_or_none(s.heart_rate), "bpm");
      f.zone_kind = ZoneKind::kHeartRate;
      f.zone = s.hr_zone;
      f.gauge = s.hr_gauge;
      break;
    case FieldId::kAvgHeartRate:
      f = make("AVG HR", int_or_none(s.avg_heart_rate), "bpm");
      break;
    case FieldId::kMaxHeartRate:
      f = make("MAX HR", int_or_none(s.max_heart_rate), "bpm");
      break;
    case FieldId::kPower3s:
      power("PWR 3S", s.power_3s);
      f.zone_kind = ZoneKind::kPower;
      f.zone = s.power_zone;
      break;
    case FieldId::kPower10s:
      power("PWR 10S", s.power_10s);
      f.zone_kind = ZoneKind::kPower;
      f.zone = s.power_10s_zone;
      break;
    case FieldId::kPower:
      power("POWER", s.power_instant);
      f.zone_kind = ZoneKind::kPower;
      f.zone = s.power_instant_zone;
      break;
    case FieldId::kAvgPower:
      power("AVG PWR", s.avg_power);
      break;
    case FieldId::kMaxPower:
      power("MAX PWR", s.max_power);
      break;
    case FieldId::kNormalizedPower:
      power("NP", s.normalized_power);
      break;
    case FieldId::kIntensityFactor:
      f = make("IF", s.intensity_factor ? fmt("%.2f", *s.intensity_factor) : kNone, "");
      break;
    case FieldId::kTss:
      f = make("TSS", s.tss ? fmt("%.0f", *s.tss) : kNone, "");
      break;
    case FieldId::kKilojoules:
      f = make("KJ", fmt("%.0f", s.kilojoules), "kJ");
      break;
    case FieldId::kCadence:
      f = make("CAD", s.cadence_rpm ? fmt("%.0f", *s.cadence_rpm) : kNone, "rpm");
      break;
    case FieldId::kAvgCadence:
      f = make("AVG CAD", int_or_none(s.avg_cadence), "rpm");
      break;
    case FieldId::kTemperature: {
      std::optional<float> t = s.temperature_c;
      if (t && u == Units::kImperial) t = *t * 9.f / 5.f + 32.f;
      f = make("TEMP", t ? fmt("%.0f", *t) : kNone, u == Units::kMetric ? "°C" : "°F");
      break;
    }
    case FieldId::kBattery:
      f = make("BATT", int_or_none(s.battery_pct), "%");
      break;
    case FieldId::kLapNumber:
      f = make("LAP", s.lap_number > 0 ? std::to_string(s.lap_number) : std::string(kNone), "");
      break;
    case FieldId::kLapTime:
      f = make("LAP TIME", s.lap_number > 0 ? format_duration(s.lap_ms) : std::string(kNone), "");
      break;
    case FieldId::kLapDistance: {
      const double d = u == Units::kMetric ? s.lap_distance_m / 1000.0 : s.lap_distance_m / kMetersPerMile;
      f = make("LAP DIST", s.lap_number > 0 ? fmt(d < 100.0 ? "%.2f" : "%.1f", d) : std::string(kNone),
               u == Units::kMetric ? "km" : "mi");
      break;
    }
    case FieldId::kLapAvgSpeed:
      f = make("LAP SPD", speed_value(s.lap_avg_speed_mps, u), speed_unit(u));
      break;
    case FieldId::kLapAvgPower:
      power("LAP PWR", s.lap_avg_power);
      break;
    case FieldId::kLapAvgHeartRate:
      f = make("LAP HR", int_or_none(s.lap_avg_heart_rate), "bpm");
      break;
    case FieldId::kLastLapTime:
      f = make("LAST LAP", s.last_lap_ms ? format_duration(*s.last_lap_ms) : std::string(kNone), "");
      break;
    case FieldId::kTurnDistance:
      f = short_distance("TURN", s.turn_distance_m, u);
      break;
    case FieldId::kDistRemaining: {
      f = make("TO GO", kNone, u == Units::kMetric ? "km" : "mi");
      if (s.route_remaining_m) {
        const double d = u == Units::kMetric ? *s.route_remaining_m / 1000.0 : *s.route_remaining_m / kMetersPerMile;
        f.value = fmt(d < 100.0 ? "%.2f" : "%.1f", d);
      }
      break;
    }
    case FieldId::kAscentRemaining:
      f = make("ASC LEFT", length_value(s.route_ascent_remaining_m, u), length_unit(u));
      break;
    case FieldId::kEta:
      f = make("ARRIVE", clock_value(s.eta_utc_s, local), "");
      break;
    case FieldId::kClimbRemaining:
      f = short_distance("CLIMB LEFT", s.climb_remaining_m, u);
      break;
    case FieldId::kClimbAscentLeft:
      f = make("CLIMB GAIN", length_value(s.climb_ascent_left_m, u), length_unit(u));
      break;
  }
  return f;
}

int max_value_chars(FieldId id) {
  switch (id) {
    case FieldId::kSpeed:
    case FieldId::kAvgSpeed:
    case FieldId::kMaxSpeed:
      return 4;
    case FieldId::kDistance:
      return 5;
    case FieldId::kMovingTime:
    case FieldId::kElapsedTime:
    case FieldId::kTimeOfDay:
    case FieldId::kLapTime:
    case FieldId::kLastLapTime:
      return 6;
    case FieldId::kLapNumber:
      return 3;
    case FieldId::kTurnDistance:
    case FieldId::kClimbRemaining:
    case FieldId::kClimbAscentLeft:
      return 4;
    case FieldId::kDistRemaining:
    case FieldId::kAscentRemaining:
      return 5;
    case FieldId::kEta:
      return 6;
    case FieldId::kLapDistance:
      return 5;
    case FieldId::kLapAvgSpeed:
    case FieldId::kLapAvgPower:
      return 4;
    case FieldId::kLapAvgHeartRate:
      return 3;
    case FieldId::kPower3s:
    case FieldId::kPower10s:
    case FieldId::kPower:
    case FieldId::kAvgPower:
    case FieldId::kMaxPower:
    case FieldId::kNormalizedPower:
      return 4;
    case FieldId::kHeartRate:
    case FieldId::kAvgHeartRate:
    case FieldId::kMaxHeartRate:
      return 3;
    case FieldId::kGrade:
    case FieldId::kAltitude:
    case FieldId::kAscent:
    case FieldId::kDescent:
      return 5;
    case FieldId::kIntensityFactor:
    case FieldId::kKilojoules:
      return 4;
    case FieldId::kTss:
    case FieldId::kCadence:
    case FieldId::kAvgCadence:
    case FieldId::kTemperature:
    case FieldId::kBattery:
      return 3;
  }
  return 4;
}

}  // namespace hog

namespace hog {
namespace {

struct FieldInfo {
  FieldId id;
  std::string_view key, name, group;
};

constexpr std::string_view kSpeedG = "Speed";
constexpr std::string_view kDistG = "Distance and time";
constexpr std::string_view kElevG = "Elevation";
constexpr std::string_view kHrG = "Heart rate";
constexpr std::string_view kPowerG = "Power";
constexpr std::string_view kCadG = "Cadence";
constexpr std::string_view kDevG = "Device";
constexpr std::string_view kLapG = "Laps";
constexpr std::string_view kNavG = "Navigation";

constexpr FieldInfo kFields[] = {
    {FieldId::kSpeed, "speed", "Speed", kSpeedG},
    {FieldId::kAvgSpeed, "avg_speed", "Average speed", kSpeedG},
    {FieldId::kMaxSpeed, "max_speed", "Maximum speed", kSpeedG},
    {FieldId::kDistance, "distance", "Distance", kDistG},
    {FieldId::kMovingTime, "moving_time", "Moving time", kDistG},
    {FieldId::kElapsedTime, "elapsed_time", "Elapsed time", kDistG},
    {FieldId::kTimeOfDay, "time_of_day", "Time of day", kDistG},
    {FieldId::kAltitude, "altitude", "Altitude", kElevG},
    {FieldId::kAscent, "ascent", "Total ascent", kElevG},
    {FieldId::kDescent, "descent", "Total descent", kElevG},
    {FieldId::kGrade, "grade", "Grade", kElevG},
    {FieldId::kHeartRate, "heart_rate", "Heart rate", kHrG},
    {FieldId::kAvgHeartRate, "avg_heart_rate", "Average heart rate", kHrG},
    {FieldId::kMaxHeartRate, "max_heart_rate", "Maximum heart rate", kHrG},
    {FieldId::kPower3s, "power_3s", "Power, 3 s average", kPowerG},
    {FieldId::kPower10s, "power_10s", "Power, 10 s average", kPowerG},
    {FieldId::kPower, "power", "Power, instant", kPowerG},
    {FieldId::kAvgPower, "avg_power", "Average power", kPowerG},
    {FieldId::kMaxPower, "max_power", "Maximum power", kPowerG},
    {FieldId::kNormalizedPower, "normalized_power", "Normalized power", kPowerG},
    {FieldId::kIntensityFactor, "intensity_factor", "Intensity factor", kPowerG},
    {FieldId::kTss, "tss", "Training stress score", kPowerG},
    {FieldId::kKilojoules, "kilojoules", "Work (kJ)", kPowerG},
    {FieldId::kCadence, "cadence", "Cadence", kCadG},
    {FieldId::kAvgCadence, "avg_cadence", "Average cadence", kCadG},
    {FieldId::kTemperature, "temperature", "Temperature", kDevG},
    {FieldId::kBattery, "battery", "Battery", kDevG},
    {FieldId::kLapNumber, "lap_number", "Lap number", kLapG},
    {FieldId::kLapTime, "lap_time", "Lap time", kLapG},
    {FieldId::kLapDistance, "lap_distance", "Lap distance", kLapG},
    {FieldId::kLapAvgSpeed, "lap_avg_speed", "Lap average speed", kLapG},
    {FieldId::kLapAvgPower, "lap_avg_power", "Lap average power", kLapG},
    {FieldId::kLapAvgHeartRate, "lap_avg_heart_rate", "Lap average heart rate", kLapG},
    {FieldId::kLastLapTime, "last_lap_time", "Last lap time", kLapG},
    {FieldId::kTurnDistance, "turn_distance", "Distance to next turn", kNavG},
    {FieldId::kDistRemaining, "dist_remaining", "Distance left on route", kNavG},
    {FieldId::kAscentRemaining, "ascent_remaining", "Climbing left on route", kNavG},
    {FieldId::kEta, "eta", "Arrival time", kNavG},
    {FieldId::kClimbRemaining, "climb_remaining", "Distance to top of climb", kNavG},
    {FieldId::kClimbAscentLeft, "climb_ascent_left", "Climbing left on climb", kNavG},
};
static_assert(sizeof kFields / sizeof kFields[0] == kFieldCount, "every FieldId needs an entry");

const FieldInfo& info(FieldId id) { return kFields[static_cast<int>(id)]; }

}  // namespace

std::string_view field_key(FieldId id) { return info(id).key; }
std::string_view field_name(FieldId id) { return info(id).name; }
std::string_view field_group(FieldId id) { return info(id).group; }

std::optional<FieldId> field_from_key(std::string_view key) {
  for (const FieldInfo& f : kFields) {
    if (f.key == key) return f.id;
  }
  return std::nullopt;
}

}  // namespace hog
