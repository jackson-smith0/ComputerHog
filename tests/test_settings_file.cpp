#include <doctest/doctest.h>

#include <algorithm>
#include <string>

#include "core/settings/settings_file.hpp"

using namespace hog;

namespace {
bool has_error(const SettingsLoad& l, const std::string& text) {
  return std::find(l.errors.begin(), l.errors.end(), text) != l.errors.end();
}
}  // namespace

TEST_CASE("settings: empty text gives defaults without errors") {
  const auto l = parse_settings_json("");
  CHECK(l.errors.empty());
  CHECK(l.settings.profile.ftp_w == doctest::Approx(250));
  CHECK(l.settings.profile.max_hr == 190);
  CHECK(l.settings.profile.units == Units::kMetric);
  CHECK_FALSE(l.settings.dark_theme);
  CHECK(l.settings.utc_offset_min == 0);
  CHECK(l.settings.profile.auto_pause.enabled);
}

TEST_CASE("settings: round trip") {
  Settings s;
  s.profile.ftp_w = 280;
  s.profile.max_hr = 182;
  s.profile.units = Units::kImperial;
  s.profile.wheel_circumference_m = 2.096f;
  s.profile.hr_zone_upper_pct = {55, 65, 78, 88};
  s.profile.power_zone_upper_pct = {50, 70, 85, 100, 115, 140};
  s.profile.auto_pause.enabled = false;
  s.profile.auto_pause.pause_below_mps = 5.0f / 3.6f;
  s.dark_theme = true;
  s.brightness_pct = 40;
  s.utc_offset_min = -300;
  const auto l = parse_settings_json(write_settings_json(s));
  CHECK(l.errors.empty());
  const auto& p = l.settings.profile;
  CHECK(p.ftp_w == doctest::Approx(280));
  CHECK(p.max_hr == 182);
  CHECK(p.units == Units::kImperial);
  CHECK(p.wheel_circumference_m == doctest::Approx(2.096f));
  CHECK(p.hr_zone_upper_pct == std::array<int, 4>{55, 65, 78, 88});
  CHECK(p.power_zone_upper_pct == std::array<int, 6>{50, 70, 85, 100, 115, 140});
  CHECK_FALSE(p.auto_pause.enabled);
  CHECK(p.auto_pause.pause_below_mps * 3.6f == doctest::Approx(5.0f));
  CHECK(p.auto_pause.resume_above_mps == doctest::Approx(p.auto_pause.pause_below_mps * 1.5f));
  CHECK(l.settings.dark_theme);
  CHECK(l.settings.brightness_pct == 40);
  CHECK(l.settings.utc_offset_min == -300);
}

TEST_CASE("settings: each bad value is reported and the default kept") {
  const auto l = parse_settings_json(R"({
    "version": 1,
    "units": "furlongs",
    "theme": 3,
    "utc_offset_min": 2000,
    "ftp_w": "lots",
    "max_hr": -5,
    "hr_zones_pct": [60, 50, 80, 90],
    "power_zones_pct": [55, 75],
    "wheel_mm": 9000,
    "auto_pause": "yes",
    "auto_pause_kmh": 0,
    "colour": "blue"
  })");
  CHECK(has_error(l, "units: expected \"metric\" or \"imperial\", using metric"));
  CHECK(has_error(l, "theme: expected \"light\" or \"dark\", using light"));
  CHECK(has_error(l, "utc_offset_min: 2000 is outside -720 to 840, using 0"));
  CHECK(has_error(l, "ftp_w: expected a number, using 250"));
  CHECK(has_error(l, "max_hr: -5 is outside 100 to 230, using 190"));
  CHECK(has_error(l, "hr_zones_pct: expected 4 rising numbers from 30 to 100, using 60, 70, 80, 90"));
  CHECK(has_error(l, "power_zones_pct: expected 6 rising numbers from 30 to 250, using 55, 75, 90, 105, 120, 150"));
  CHECK(has_error(l, "wheel_mm: 9000 is outside 1000 to 2500, using 2105"));
  CHECK(has_error(l, "auto_pause: expected true or false, using true"));
  CHECK(has_error(l, "auto_pause_kmh: 0 is outside 1 to 15, using 3.6"));
  CHECK(has_error(l, "unknown setting \"colour\" ignored"));
  CHECK(l.errors.size() == 11);
  CHECK(l.settings.profile.ftp_w == doctest::Approx(250));
  CHECK(l.settings.profile.units == Units::kMetric);
  CHECK(l.settings.profile.wheel_circumference_m == doctest::Approx(2.105f));
}

TEST_CASE("settings: not JSON or wrong version gives defaults") {
  auto l = parse_settings_json("ftp = 300");
  CHECK(has_error(l, "not a settings file (invalid JSON): using defaults"));
  l = parse_settings_json(R"({"version": 2, "ftp_w": 300})");
  CHECK(has_error(l, "unsupported version (expected 1): using defaults"));
  CHECK(l.settings.profile.ftp_w == doctest::Approx(250));
}

TEST_CASE("settings: a partial file keeps defaults for the rest") {
  const auto l = parse_settings_json(R"({"version": 1, "ftp_w": 300})");
  CHECK(l.errors.empty());
  CHECK(l.settings.profile.ftp_w == doctest::Approx(300));
  CHECK(l.settings.profile.max_hr == 190);
}

namespace {
// The device changing only the theme and brightness.
std::optional<std::string> set_display(std::string_view original, bool dark, int brightness_pct) {
  DeviceSettings d;
  d.dark_theme = dark;
  d.brightness_pct = brightness_pct;
  return set_device_settings_in_json(original, d);
}
}  // namespace

TEST_CASE("settings: saving the theme keeps everything else in the file") {
  const auto out = set_display(
      R"({"version": 1, "ftp_w": "abc", "colour": "red", "max_hr": 180, "theme": "light"})", true, 80);
  REQUIRE(out.has_value());
  const auto l = parse_settings_json(*out);
  CHECK(l.settings.dark_theme);
  CHECK(l.settings.profile.max_hr == 180);
  // The rider's mistakes stay for them to fix; they are not replaced by defaults.
  CHECK(out->find("\"colour\"") != std::string::npos);
  CHECK(out->find("\"abc\"") != std::string::npos);
  CHECK(has_error(l, "unknown setting \"colour\" ignored"));
}

TEST_CASE("settings: the theme is not saved over a file that cannot be read") {
  CHECK_FALSE(set_display("{ftp_w: 250", true, 80).has_value());
  CHECK_FALSE(set_display(R"({"version": 2, "ftp_w": 300})", true, 80).has_value());
  CHECK_FALSE(set_display("[1, 2]", true, 80).has_value());
}

TEST_CASE("settings: saving the theme with no file writes the defaults") {
  const auto out = set_display("", true, 80);
  REQUIRE(out.has_value());
  const auto l = parse_settings_json(*out);
  CHECK(l.errors.empty());
  CHECK(l.settings.dark_theme);
  CHECK(l.settings.profile.ftp_w == doctest::Approx(250));
}

TEST_CASE("settings: saving the theme beside a key that differs only in case") {
  const auto out = set_display(R"({"version": 1, "Theme": "light"})", true, 80);
  REQUIRE(out.has_value());
  const auto l = parse_settings_json(*out);
  CHECK(l.settings.dark_theme);
  CHECK(out->find("\"Theme\"") != std::string::npos);  // the rider's own key is left alone

  const auto again = set_display(*out, false, 80);
  REQUIRE(again.has_value());
  CHECK_FALSE(parse_settings_json(*again).settings.dark_theme);
}

TEST_CASE("settings: saving the display sets the brightness too") {
  const auto out = set_display(R"({"version": 1, "brightness_pct": 20})", false, 100);
  REQUIRE(out.has_value());
  const auto l = parse_settings_json(*out);
  CHECK(l.errors.empty());
  CHECK(l.settings.brightness_pct == 100);
  CHECK_FALSE(l.settings.dark_theme);
}

TEST_CASE("settings: brightness defaults to 60 and refuses values out of range") {
  CHECK(parse_settings_json(R"({"version": 1})").settings.brightness_pct == 60);
  const auto l = parse_settings_json(R"({"version": 1, "brightness_pct": 5})");
  CHECK(l.settings.brightness_pct == 60);
  CHECK(has_error(l, "brightness_pct: 5 is outside 10 to 100, using 60"));
}

TEST_CASE("settings: whole-number settings refuse fractions") {
  const auto l = parse_settings_json(R"({"version": 1, "max_hr": 180.9, "utc_offset_min": 60.5})");
  CHECK(l.settings.profile.max_hr == 190);
  CHECK(l.settings.utc_offset_min == 0);
  CHECK(has_error(l, "max_hr: 180.9 is not a whole number, using 190"));
  CHECK(l.errors.size() == 2);
}

TEST_CASE("settings: time zone, 12/24 hours, automatic time and the clock adjustment") {
  const auto l = parse_settings_json(
      R"({"version": 1, "time_zone": "America/New_York", "clock_24h": false, "time_auto": false,
          "clock_adjust_s": -4740})");
  CHECK(l.errors.empty());
  CHECK(l.settings.time_zone == "America/New_York");
  CHECK_FALSE(l.settings.clock_24h);
  CHECK_FALSE(l.settings.time_auto);
  CHECK(l.settings.clock_adjust_s == -4740);

  const Settings d = parse_settings_json(R"({"version": 1})").settings;
  CHECK(d.time_zone.empty());
  CHECK(d.clock_24h);
  CHECK(d.time_auto);
  CHECK(d.clock_adjust_s == 0);

  const auto bad = parse_settings_json(R"({"version": 1, "time_zone": "Mars/Olympus"})");
  CHECK(bad.settings.time_zone.empty());
  CHECK(has_error(bad, "time_zone: not a zone this device knows, using utc_offset_min"));
}

TEST_CASE("settings: the device saves its time settings and can drop the zone") {
  DeviceSettings d;
  d.time_zone = "Europe/Paris";
  d.clock_24h = false;
  d.time_auto = false;
  d.clock_adjust_s = 120;
  const auto out = set_device_settings_in_json(R"({"version": 1, "utc_offset_min": 60, "x": 1})", d);
  REQUIRE(out.has_value());
  const auto l = parse_settings_json(*out);
  CHECK(l.settings.time_zone == "Europe/Paris");
  CHECK_FALSE(l.settings.clock_24h);
  CHECK_FALSE(l.settings.time_auto);
  CHECK(l.settings.clock_adjust_s == 120);
  CHECK(l.settings.utc_offset_min == 60);
  CHECK(out->find("\"x\"") != std::string::npos);

  d.time_zone.clear();
  const auto again = set_device_settings_in_json(*out, d);
  REQUIRE(again.has_value());
  CHECK(again->find("time_zone") == std::string::npos);

  Settings round;
  round.time_zone = "Asia/Kolkata";
  round.clock_adjust_s = -5;
  const Settings back = parse_settings_json(write_settings_json(round)).settings;
  CHECK(back.time_zone == "Asia/Kolkata");
  CHECK(back.clock_adjust_s == -5);
}
