#include "ui/config_checks.hpp"

#include "core/nav/rwgps_sync.hpp"
#include "core/settings/settings_file.hpp"
#include "ui/pages_file.hpp"

namespace hog {

namespace {

bool no_errors(const std::vector<std::string>& errors, std::string& why) {
  if (errors.empty()) return true;
  why = errors.front();
  return false;
}

}  // namespace

ConfigChecks device_config_checks() {
  ConfigChecks c;
  c.settings = [](std::string_view text, std::string& why) {
    // No text at all would reset every setting to its default: never what the phone means.
    if (text.find_first_not_of(" \t\r\n") == std::string_view::npos) {
      why = "the file is empty";
      return false;
    }
    // Unknown keys are ignored, as at start-up: the phone keeps keys it does not know, so a
    // file read from the device must be accepted back. Their lines come last in errors.
    const SettingsLoad load = parse_settings_json(text);
    if (load.errors.size() == load.unknown_keys.size()) return true;
    why = load.errors.front();
    return false;
  };
  c.rwgps = [](std::string_view text, std::string& why) {
    why = rwgps_account_problem(text);
    return why.empty();
  };
  c.pages = [](std::string_view text, std::string& why) {
    const PagesLoad load = parse_pages_json(text);
    if (load.used_defaults && load.errors.empty()) {
      why = "no pages";
      return false;
    }
    return no_errors(load.errors, why);
  };
  return c;
}

}  // namespace hog
