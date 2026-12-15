#pragma once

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
  int utc_offset_min = 0;
};

struct SettingsLoad {
  Settings settings;
  std::vector<std::string> errors;  // one line per problem; each problem keeps the default
  // Keys this version does not know. They are ignored, and their lines come last in errors.
  std::vector<std::string> unknown_keys;
};

// Reads settings.json. Empty text (no file yet) gives the defaults without errors.
SettingsLoad parse_settings_json(std::string_view json);
std::string write_settings_json(const Settings& s);
// Returns `original` with only the theme and brightness changed (the two settings the device
// itself changes), keeping every other key as written (even unknown or invalid ones). Empty
// text gives the defaults. Nothing for a file that is not valid version 1 JSON, so it is never
// overwritten.
std::optional<std::string> set_display_in_settings_json(std::string_view original, bool dark,
                                                        int brightness_pct);

}  // namespace hog
