#pragma once

#include "core/util/local_time.hpp"

#include <optional>
#include <string>
#include <string_view>

#include "core/ride/profile.hpp"
#include "core/ride/snapshot.hpp"

namespace hog {

enum class FieldId {
  kSpeed, kAvgSpeed, kMaxSpeed, kDistance, kMovingTime, kElapsedTime, kTimeOfDay,
  kAltitude, kAscent, kDescent, kGrade, kHeartRate, kAvgHeartRate, kMaxHeartRate,
  kPower3s, kPower10s, kPower, kAvgPower, kMaxPower, kNormalizedPower, kIntensityFactor,
  kTss, kKilojoules, kCadence, kAvgCadence, kTemperature, kBattery,
  kLapNumber, kLapTime, kLapDistance, kLapAvgSpeed, kLapAvgPower, kLapAvgHeartRate, kLastLapTime,
  kTurnDistance, kDistRemaining, kAscentRemaining, kEta, kClimbRemaining, kClimbAscentLeft
};

inline constexpr int kFieldCount = static_cast<int>(FieldId::kClimbAscentLeft) + 1;

// Stable key used in pages.json. Never change a key once shipped.
std::string_view field_key(FieldId id);
std::optional<FieldId> field_from_key(std::string_view key);
// Human name and group for the page editor.
std::string_view field_name(FieldId id);
std::string_view field_group(FieldId id);

enum class ZoneKind { kNone, kHeartRate, kPower };

struct FormattedField {
  std::string label;
  std::string value;  // "--" when there is no data
  std::string unit;
  ZoneKind zone_kind = ZoneKind::kNone;
  std::optional<int> zone;  // 0-based
  std::optional<float> gauge;  // heart rate only: where it sits on the zone gauge, 0 to 1
};

// Which zones a field is coloured by, whatever its value: heart rate, and power over 3 s, 10 s
// and instant. kNone for every other field.
ZoneKind field_zone_kind(FieldId id);

FormattedField format_field(FieldId id, const RideSnapshot& s, Units units,
                            const LocalTime& local = LocalTime{});

// M:SS below one hour, H:MM:SS from one hour, hours unbounded.
std::string format_duration(Millis ms);

// A short distance as the TURN field shows it: "250" m, "1.2" km, "800" ft or "0.4" mi.
FormattedField format_short_distance(double m, Units units);

// Width of the widest expected value in digit widths ('.' and ':' count as half, rounded up).
int max_value_chars(FieldId id);

}  // namespace hog
