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

FormattedField format_field(FieldId id, const RideSnapshot& s, Units u, int utc_offset_min) {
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
    case FieldId::kTimeOfDay: {
      f = make("CLOCK", kNone, "");
      if (s.utc_s) {
        const long long local = *s.utc_s + static_cast<long long>(utc_offset_min) * 60;
        const long long day = ((local % 86400) + 86400) % 86400;
        char buf[8];
        std::snprintf(buf, sizeof buf, "%02lld:%02lld", day / 3600, (day / 60) % 60);
        f.value = buf;
      }
      break;
    }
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
      break;
    case FieldId::kPower:
      power("POWER", s.power_instant);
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
      return 6;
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
