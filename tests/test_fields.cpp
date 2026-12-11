#include <doctest/doctest.h>

#include <set>
#include <string>

#include "core/ride/fields.hpp"

using namespace hog;

TEST_CASE("speed metric and imperial") {
  RideSnapshot s;
  s.speed_mps = 10.f;
  auto m = format_field(FieldId::kSpeed, s, Units::kMetric);
  CHECK(m.label == "SPEED");
  CHECK(m.value == "36.0");
  CHECK(m.unit == "km/h");
  auto i = format_field(FieldId::kSpeed, s, Units::kImperial);
  CHECK(i.value == "22.4");
  CHECK(i.unit == "mph");
}

TEST_CASE("distance precision switch") {
  RideSnapshot s;
  s.distance_m = 99'994;
  CHECK(format_field(FieldId::kDistance, s, Units::kMetric).value == "99.99");
  s.distance_m = 123'456;
  CHECK(format_field(FieldId::kDistance, s, Units::kMetric).value == "123.5");
  s.distance_m = 160'934.4;
  auto f = format_field(FieldId::kDistance, s, Units::kImperial);
  CHECK(f.value == "100.0");
  CHECK(f.unit == "mi");
}

TEST_CASE("durations") {
  CHECK(format_duration(0) == "0:00");
  CHECK(format_duration(59'000) == "0:59");
  CHECK(format_duration(3'723'000) == "1:02:03");
  CHECK(format_duration(36'252'000) == "10:04:12");
  CHECK(format_duration(-5) == "0:00");
}

TEST_CASE("missing values show --") {
  RideSnapshot s;
  auto f = format_field(FieldId::kHeartRate, s, Units::kMetric);
  CHECK(f.value == "--");
  CHECK(f.unit == "bpm");
  CHECK_FALSE(f.zone.has_value());
}

TEST_CASE("power zone attached") {
  RideSnapshot s;
  s.power_3s = 260;
  s.power_zone = 3;
  auto f = format_field(FieldId::kPower3s, s, Units::kMetric);
  CHECK(f.value == "260");
  CHECK(f.unit == "W");
  CHECK(f.zone_kind == ZoneKind::kPower);
  CHECK(*f.zone == 3);
}

TEST_CASE("heart rate zone attached") {
  RideSnapshot s;
  s.heart_rate = 150;
  s.hr_zone = 2;
  auto f = format_field(FieldId::kHeartRate, s, Units::kMetric);
  CHECK(f.zone_kind == ZoneKind::kHeartRate);
  CHECK(*f.zone == 2);
}

TEST_CASE("altitude in feet") {
  RideSnapshot s;
  s.altitude_m = 100.f;
  auto f = format_field(FieldId::kAltitude, s, Units::kImperial);
  CHECK(f.value == "328");
  CHECK(f.unit == "ft");
}

TEST_CASE("grade and intensity factor decimals") {
  RideSnapshot s;
  s.grade_pct = -4.26f;
  s.intensity_factor = 0.8349f;
  CHECK(format_field(FieldId::kGrade, s, Units::kMetric).value == "-4.3");
  CHECK(format_field(FieldId::kGrade, s, Units::kMetric).unit == "%");
  CHECK(format_field(FieldId::kIntensityFactor, s, Units::kMetric).value == "0.83");
}

TEST_CASE("temperature in fahrenheit") {
  RideSnapshot s;
  s.temperature_c = 20.f;
  CHECK(format_field(FieldId::kTemperature, s, Units::kImperial).value == "68");
}

TEST_CASE("time of day with offset") {
  RideSnapshot s;
  s.utc_s = 1'700'000'000;
  CHECK(format_field(FieldId::kTimeOfDay, s, Units::kMetric, -300).value == "17:13");
  CHECK(format_field(FieldId::kTimeOfDay, s, Units::kMetric).value == "22:13");
}

TEST_CASE("every FieldId formats without crashing on an empty snapshot") {
  RideSnapshot s;
  for (int i = 0; i <= static_cast<int>(FieldId::kBattery); ++i) {
    auto id = static_cast<FieldId>(i);
    auto f = format_field(id, s, Units::kMetric);
    CHECK_FALSE(f.label.empty());
    CHECK_FALSE(f.value.empty());
    CHECK(max_value_chars(id) >= 3);
  }
}

TEST_CASE("max value chars") {
  CHECK(max_value_chars(FieldId::kSpeed) == 4);
  CHECK(max_value_chars(FieldId::kDistance) == 5);
  CHECK(max_value_chars(FieldId::kMovingTime) == 6);
  CHECK(max_value_chars(FieldId::kHeartRate) == 3);
  CHECK(max_value_chars(FieldId::kGrade) == 5);
}

TEST_CASE("field keys are unique and round-trip") {
  std::set<std::string> keys;
  for (int i = 0; i < kFieldCount; ++i) {
    const auto id = static_cast<FieldId>(i);
    const std::string key{field_key(id)};
    CHECK_FALSE(key.empty());
    CHECK(keys.insert(key).second);
    REQUIRE(field_from_key(key).has_value());
    CHECK(*field_from_key(key) == id);
    CHECK_FALSE(std::string(field_name(id)).empty());
    CHECK_FALSE(std::string(field_group(id)).empty());
  }
  CHECK(keys.size() == 40);
  CHECK(field_key(FieldId::kSpeed) == "speed");
  CHECK(field_key(FieldId::kPower3s) == "power_3s");
  CHECK(field_key(FieldId::kHeartRate) == "heart_rate");
  CHECK_FALSE(field_from_key("warp_speed").has_value());
  CHECK_FALSE(field_from_key("").has_value());
}

TEST_CASE("fields: navigation fields format and show -- without a route") {
  RideSnapshot s;
  for (FieldId id : {FieldId::kTurnDistance, FieldId::kDistRemaining, FieldId::kAscentRemaining, FieldId::kEta,
                     FieldId::kClimbRemaining, FieldId::kClimbAscentLeft}) {
    CAPTURE(field_key(id));
    CHECK(format_field(id, s, Units::kMetric).value == "--");
    CHECK(field_group(id) == "Navigation");
  }
  s.turn_distance_m = 254;
  auto f = format_field(FieldId::kTurnDistance, s, Units::kMetric);
  CHECK(f.label == "TURN");
  CHECK(f.value == "250");
  CHECK(f.unit == "m");
  s.turn_distance_m = 1500;
  f = format_field(FieldId::kTurnDistance, s, Units::kMetric);
  CHECK(f.value == "1.5");
  CHECK(f.unit == "km");
  s.turn_distance_m = 80;
  f = format_field(FieldId::kTurnDistance, s, Units::kImperial);
  CHECK(f.value == "260");
  CHECK(f.unit == "ft");
  s.turn_distance_m = 800;
  f = format_field(FieldId::kTurnDistance, s, Units::kImperial);
  CHECK(f.value == "0.50");
  CHECK(f.unit == "mi");
  s.turn_distance_m = -12;  // just past the turn
  CHECK(format_field(FieldId::kTurnDistance, s, Units::kMetric).value == "0");

  s.route_remaining_m = 12345;
  f = format_field(FieldId::kDistRemaining, s, Units::kMetric);
  CHECK(f.label == "TO GO");
  CHECK(f.value == "12.35");
  CHECK(f.unit == "km");
  s.route_ascent_remaining_m = 116.f;
  CHECK(format_field(FieldId::kAscentRemaining, s, Units::kMetric).value == "116");
  s.eta_utc_s = 1700000000;  // 22:13 UTC
  CHECK(format_field(FieldId::kEta, s, Units::kMetric, -480).value == "14:13");
  s.climb_remaining_m = 600;
  CHECK(format_field(FieldId::kClimbRemaining, s, Units::kMetric).value == "600");
  s.climb_ascent_left_m = 30.f;
  CHECK(format_field(FieldId::kClimbAscentLeft, s, Units::kImperial).value == "98");
}
