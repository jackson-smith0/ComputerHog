#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace hog {

// GitHub's "latest release" API for this repository. Public, so no token is needed.
inline constexpr const char* kLatestReleaseUrl =
    "https://api.github.com/repos/jackson-smith0/ComputerHog/releases/latest";
// The release assets the device installs: the image, and its signature from tools/ota/sign.py.
inline constexpr const char* kFirmwareAsset = "computerhog.bin";
inline constexpr const char* kSignatureAsset = "computerhog.bin.sig";

struct ReleaseInfo {
  std::string tag;  // "v1.2.3"
  std::string firmware_url;
  std::uint32_t firmware_size = 0;
  std::string signature_url;
};

struct ReleaseParse {
  std::optional<ReleaseInfo> release;
  std::string error;  // why there is none, for the screen
};

// Reads the JSON GitHub answers for the latest release. A release without both assets, or
// with a tag that is not a version, gives an error instead.
ReleaseParse parse_latest_release(std::string_view json);

}  // namespace hog
