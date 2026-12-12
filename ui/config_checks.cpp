#include "ui/config_checks.hpp"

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
    return no_errors(parse_settings_json(text).errors, why);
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
