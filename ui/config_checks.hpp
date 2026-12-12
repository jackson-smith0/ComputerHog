#pragma once

#include "core/transfer/route_receiver.hpp"

namespace hog {

// The checks the device applies to settings.json and pages.json sent from the phone: any
// problem parse_settings_json or parse_pages_json reports refuses the whole file.
ConfigChecks device_config_checks();

}  // namespace hog
