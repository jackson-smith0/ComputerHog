#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/ride/profile.hpp"

namespace hog {

// Backlight levels offered on the device, and the one used without a setting.
inline constexpr int kBrightnessSteps[] = {20, 40, 60, 80, 100};
inline constexpr int kDefaultBrightnessPct = 60;

// Everything kept in settings.json.
struct Settings {
  UserProfile profile;
  bool dark_theme = false;
  int brightness_pct = kDefaultBrightnessPct;
  int utc_offset_min = 0;  // used when there is no time_zone
  std::string time_zone;   // an id from time_zones(), or empty
  bool clock_24h = true;
  bool time_auto = true;   // GNSS time; false: the time set by hand
  std::int64_t clock_adjust_s = 0;  // added to the unit's clock (see RideEngine::set_clock_adjust)
};

// The settings the device itself changes, written back with set_device_settings_in_json.
struct DeviceSettings {
  bool dark_theme = false;
  int brightness_pct = kDefaultBrightnessPct;
  std::string time_zone;
  bool clock_24h = true;
  bool time_auto = true;
  std::int64_t clock_adjust_s = 0;
  // Settings > Zones. Only once the rider set them on the device; otherwise the file keeps
  // what it has (even a value it could not read).
  std::optional<float> ftp_w;
  std::optional<int> max_hr;
};
DeviceSettings device_settings_of(const Settings& s);

// How far a clock adjustment may go: ten years either way.
inline constexpr std::int64_t kMaxClockAdjustS = 10LL * 366 * 86400;

struct SettingsLoad {
  Settings settings;
  std::vector<std::string> errors;  // one line per problem; each problem keeps the default
  // Keys this version does not know. They are ignored, and their lines come last in errors.
  std::vector<std::string> unknown_keys;
};

// Reads settings.json. Empty text (no file yet) gives the defaults without errors.
SettingsLoad parse_settings_json(std::string_view json);
std::string write_settings_json(const Settings& s);
// Returns `original` with only the settings the device changes replaced (theme, brightness,
// time zone, 12/24 hours, automatic time, the clock adjustment, FTP and max heart rate), keeping every other key as
// written (even unknown or invalid ones). An empty time zone removes the key, so utc_offset_min
// applies again. Empty text gives the defaults. Nothing for a file that is not valid version 1
// JSON, so it is never overwritten.
std::optional<std::string> set_device_settings_in_json(std::string_view original,
                                                       const DeviceSettings& d);

}  // namespace hog
