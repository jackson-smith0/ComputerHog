#include <doctest/doctest.h>

#include "core/update/boot_guard.hpp"
#include "core/update/release_info.hpp"
#include "core/update/version.hpp"

using namespace hog;

TEST_CASE("update: versions as git describes them") {
  const auto v = parse_firmware_version("v1.2.3");
  REQUIRE(v);
  CHECK(v->major == 1);
  CHECK(v->minor == 2);
  CHECK(v->patch == 3);
  CHECK(v->commits_after == 0);
  CHECK_FALSE(v->dirty);
  const auto d = parse_firmware_version("v0.4.0-12-g9a68766-dirty");
  REQUIRE(d);
  CHECK(d->commits_after == 12);
  CHECK(d->dirty);
  CHECK(parse_firmware_version("2.0")->patch == 0);
  CHECK_FALSE(parse_firmware_version("9a68766"));
  CHECK_FALSE(parse_firmware_version("v1.2.3-beta"));
  CHECK_FALSE(parse_firmware_version("v1"));
  CHECK_FALSE(parse_firmware_version(""));
}

TEST_CASE("update: a signed image must be newer and match its release") {
  // Pushed from a computer: newer than the one running.
  CHECK(image_version_problem("v0.5.0", "v0.4.0", "") == "");
  CHECK(image_version_problem("v0.4.0-3-gabc1234", "v0.4.0", "") == "");
  CHECK(image_version_problem("v0.4.0-3-gabc1234-dirty", "v0.4.0-2-gfff0000", "") == "");
  // An old release or the same build again is refused, even with a good signature.
  CHECK(image_version_problem("v0.3.0", "v0.4.0", "") == "v0.3.0 is not newer than v0.4.0. Go back over USB");
  CHECK(image_version_problem("v0.4.0", "v0.4.0", "") != "");
  CHECK(image_version_problem("v0.4.0", "v0.4.0-1-gabc1234", "") != "");
  // Test builds named by hand or by bare commit hash carry no order, so they can't be pushed.
  CHECK(image_version_problem("wifi-push-test-2", "v0.4.0", "") == "wifi-push-test-2 is not a release version");
  CHECK(image_version_problem("9a68766", "v0.4.0", "") != "");
  CHECK(image_version_problem("", "v0.4.0", "") == "No version is not a release version");
  // A development build running takes any release version.
  CHECK(image_version_problem("v0.1.0", "8cdc16e", "") == "");

  // Downloaded from a GitHub release: exactly that release's version, and newer.
  CHECK(image_version_problem("v0.5.0", "v0.4.0", "v0.5.0") == "");
  CHECK(image_version_problem("v0.3.0", "v0.4.0", "v0.5.0") == "Release v0.5.0 holds v0.3.0");
  CHECK(image_version_problem("v0.5.0-1-gabc1234", "v0.4.0", "v0.5.0") != "");
  CHECK(image_version_problem("v0.4.0", "v0.4.0", "v0.4.0") != "");
}

TEST_CASE("update: only a newer release is offered") {
  CHECK(is_newer_release("v0.5.0", "v0.4.0"));
  CHECK(is_newer_release("v0.10.0", "v0.9.3"));
  CHECK_FALSE(is_newer_release("v0.4.0", "v0.4.0"));
  CHECK_FALSE(is_newer_release("v0.4.0", "v0.4.0-3-gabc1234"));
  CHECK(is_newer_release("v0.4.1", "v0.4.0-3-gabc1234-dirty"));
  CHECK_FALSE(is_newer_release("v0.3.9", "v0.4.0"));
  CHECK(is_newer_release("v0.1.0", "9a68766"));  // a build from a clone without tags
  CHECK_FALSE(is_newer_release("nightly", "v0.1.0"));
}

TEST_CASE("update: the latest release from GitHub's answer") {
  const char* json = R"({
    "tag_name": "v0.5.0", "name": "v0.5.0", "body": "Wi-Fi updates",
    "assets": [
      {"name": "computerhog.elf", "size": 9000000, "browser_download_url": "https://x/elf"},
      {"name": "computerhog.bin", "size": 880640,
       "browser_download_url": "https://github.com/jackson-smith0/ComputerHog/releases/download/v0.5.0/computerhog.bin"},
      {"name": "computerhog.bin.sig", "size": 72,
       "browser_download_url": "https://github.com/jackson-smith0/ComputerHog/releases/download/v0.5.0/computerhog.bin.sig"}
    ]})";
  const ReleaseParse r = parse_latest_release(json);
  REQUIRE(r.release);
  CHECK(r.release->tag == "v0.5.0");
  CHECK(r.release->firmware_size == 880640);
  CHECK(r.release->firmware_url.ends_with("/v0.5.0/computerhog.bin"));
  CHECK(r.release->signature_url.ends_with("/v0.5.0/computerhog.bin.sig"));
}

TEST_CASE("update: a release without a signature, or no release, is refused") {
  const ReleaseParse unsigned_release = parse_latest_release(
      R"({"tag_name": "v0.5.0", "assets": [{"name": "computerhog.bin", "size": 10, "browser_download_url": "u"}]})");
  CHECK_FALSE(unsigned_release.release);
  CHECK(unsigned_release.error == "Release v0.5.0 has no signed firmware");
  CHECK(parse_latest_release(R"({"message": "Not Found"})").error == "No release found");
  CHECK(parse_latest_release("<html>").error == "GitHub sent something unexpected");
  CHECK(parse_latest_release(R"({"tag_name": "nightly", "assets": []})").error == "Release nightly is not a version");
}

TEST_CASE("update: a trial firmware that keeps resetting is rolled back after three starts") {
  BootGuardMemory mem{0xDEADBEEF, 77};  // garbage after a power on
  CHECK(boot_guard_on_start(mem, true, true) == BootDecision::kTrial);
  CHECK(mem.starts == 1);
  CHECK(boot_guard_on_start(mem, true, false) == BootDecision::kTrial);
  CHECK(boot_guard_on_start(mem, true, false) == BootDecision::kTrial);
  CHECK(boot_guard_on_start(mem, true, false) == BootDecision::kRollBack);
  // The previous firmware starts confirmed.
  CHECK(boot_guard_on_start(mem, false, false) == BootDecision::kNormal);
  CHECK(mem.starts == 0);
}

TEST_CASE("update: a power on starts the count again, and garbage memory is ignored") {
  BootGuardMemory mem;
  mem.magic = 0x12345678;
  mem.starts = 99;
  CHECK(boot_guard_on_start(mem, true, false) == BootDecision::kTrial);  // magic wrong: reset
  CHECK(mem.starts == 1);
  boot_guard_on_start(mem, true, false);
  CHECK(boot_guard_on_start(mem, true, true) == BootDecision::kTrial);
  CHECK(mem.starts == 1);
}
