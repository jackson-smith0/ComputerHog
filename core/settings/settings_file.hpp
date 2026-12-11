#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "core/ride/profile.hpp"

namespace hog {

// Everything kept in settings.json.
struct Settings {
  UserProfile profile;
  bool dark_theme = false;
  int utc_offset_min = 0;
};

struct SettingsLoad {
  Settings settings;
  std::vector<std::string> errors;  // one line per problem; each problem keeps the default
};

// Reads settings.json. Empty text (no file yet) gives the defaults without errors.
SettingsLoad parse_settings_json(std::string_view json);
std::string write_settings_json(const Settings& s);

}  // namespace hog
