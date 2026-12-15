#include "core/update/version.hpp"

#include <charconv>
#include <tuple>

namespace hog {
namespace {

// Reads a whole number at the front of `s` and drops it from `s`.
bool take_number(std::string_view& s, int& out) {
  const char* end = s.data() + s.size();
  const auto r = std::from_chars(s.data(), end, out);
  if (r.ec != std::errc() || out < 0) return false;
  s.remove_prefix(static_cast<std::size_t>(r.ptr - s.data()));
  return true;
}

bool take(std::string_view& s, char c) {
  if (s.empty() || s.front() != c) return false;
  s.remove_prefix(1);
  return true;
}

bool is_hex(std::string_view s) {
  if (s.empty()) return false;
  for (char c : s) {
    const bool hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
    if (!hex) return false;
  }
  return true;
}

}  // namespace

std::optional<FirmwareVersion> parse_firmware_version(std::string_view s) {
  FirmwareVersion v;
  take(s, 'v');
  if (!take_number(s, v.major) || !take(s, '.') || !take_number(s, v.minor)) return std::nullopt;
  if (take(s, '.') && !take_number(s, v.patch)) return std::nullopt;
  constexpr std::string_view kDirty = "-dirty";
  if (s.size() >= kDirty.size() && s.substr(s.size() - kDirty.size()) == kDirty) {
    v.dirty = true;
    s.remove_suffix(kDirty.size());
  }
  if (s.empty()) return v;
  // "-N-gHASH"
  if (!take(s, '-') || !take_number(s, v.commits_after) || !take(s, '-') || !take(s, 'g') ||
      !is_hex(s)) {
    return std::nullopt;
  }
  return v;
}

bool is_newer_release(std::string_view candidate, std::string_view running) {
  const auto c = parse_firmware_version(candidate);
  if (!c) return false;
  const auto r = parse_firmware_version(running);
  if (!r) return true;
  return std::tie(c->major, c->minor, c->patch, c->commits_after) >
         std::tie(r->major, r->minor, r->patch, r->commits_after);
}

std::string image_version_problem(std::string_view image, std::string_view running,
                                  std::string_view release_tag) {
  const std::string img(image);
  if (!release_tag.empty() && image != release_tag) {
    return "Release " + std::string(release_tag) + " holds " + (img.empty() ? "no version" : img);
  }
  if (!parse_firmware_version(image)) {
    return (img.empty() ? std::string("No version") : img) + " is not a release version";
  }
  if (!is_newer_release(image, running)) {
    return img + " is not newer than " + std::string(running) + ". Go back over USB";
  }
  return "";
}

}  // namespace hog
