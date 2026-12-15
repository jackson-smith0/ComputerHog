#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace hog {

// A firmware version as git describes it: "v1.2.3" for a release tag, "v1.2.3-4-gabc1234" for a
// build 4 commits after it, with "-dirty" when built from uncommitted changes.
struct FirmwareVersion {
  int major = 0;
  int minor = 0;
  int patch = 0;
  int commits_after = 0;  // commits after the tag, 0 for the tagged build itself
  bool dirty = false;
};

// Reads "v1.2.3", "1.2.3", "v1.2" (patch 0), with an optional "-N-gHASH" and "-dirty" after it.
// Nothing for anything else, such as a bare commit hash from a clone without tags.
std::optional<FirmwareVersion> parse_firmware_version(std::string_view text);

// True when release `candidate` is newer than the version running. A build after a tag counts
// as newer than the tag, so v1.2.3-4-gabc is not offered v1.2.3 again. A running version that
// cannot be read (a development build) is older than every release.
bool is_newer_release(std::string_view candidate, std::string_view running);

// Why a signed image that has just been written must not be set to start, or empty when it may.
// A valid signature alone is not enough: every release and test build ever signed stays valid,
// so an old one could be sent to the unit again. `image` is the version inside the image,
// `running` the version running now and `release_tag` the GitHub release it was downloaded
// from, empty for an image pushed from a computer. A downloaded image must carry its release's
// version; any image must be newer than the one running. Going back is a USB install.
std::string image_version_problem(std::string_view image, std::string_view running,
                                  std::string_view release_tag);

}  // namespace hog
