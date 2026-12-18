#include "core/nav/route_library.hpp"

#include "core/nav/route_summary.hpp"

#include <algorithm>
#include <cctype>
#include <mutex>

namespace hog {
namespace {

constexpr std::size_t kMaxNameChars = 40;
constexpr int kOutlinePoints = 32;

std::string lower(std::string_view s) {
  std::string out(s);
  for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return out;
}

// The part after the last dot, lower case; empty without one.
std::string extension(std::string_view file) {
  const std::size_t dot = file.rfind('.');
  return dot == std::string_view::npos ? std::string() : lower(file.substr(dot + 1));
}

std::string stem(std::string_view file) {
  const std::size_t dot = file.rfind('.');
  return std::string(dot == std::string_view::npos ? file : file.substr(0, dot));
}

bool is_route_file(std::string_view file) {
  const std::string ext = extension(file);
  return ext == "gpx" || ext == "tcx" || ext == "fit";
}

}  // namespace

std::string_view course_extension(CourseFormat f) {
  switch (f) {
    case CourseFormat::kGpx: return "gpx";
    case CourseFormat::kTcx: return "tcx";
    case CourseFormat::kFit: return "fit";
  }
  return "gpx";
}

std::vector<RouteEntry> RouteLibrary::list() {
  std::vector<RouteEntry> out;
  for (const std::string& file : st_.list(kDir)) {
    const std::string ext = extension(file);
    if (ext != "gpx" && ext != "tcx" && ext != "fit") continue;
    RouteEntry e;
    e.path = std::string(kDir) + "/" + file;
    e.name = stem(file);
    if (const auto c = load(e.path)) {
      e.readable = true;
      if (!c->name.empty()) e.name = c->name;
      e.length_m = c->length_m();
      e.ascent_m = c->total_ascent_m();
      if (!c->pts.empty()) e.start = c->pts.front().pos;
      e.outline = route_outline(*c, kOutlinePoints);
    }
    out.push_back(std::move(e));
  }
  std::stable_sort(out.begin(), out.end(), [](const RouteEntry& a, const RouteEntry& b) {
    const std::string la = lower(a.name), lb = lower(b.name);
    return la != lb ? la < lb : a.path < b.path;
  });
  return out;
}

std::size_t RouteLibrary::count() {
  std::size_t n = 0;
  for (const std::string& file : st_.list(kDir)) n += is_route_file(file) ? 1 : 0;
  return n;
}

bool RouteLibrary::remove(const std::string& path) {
  const std::string prefix = std::string(kDir) + "/";
  if (path.rfind(prefix, 0) != 0) return false;
  const std::string file = path.substr(prefix.size());
  if (file.empty() || file.find('/') != std::string::npos || file.find("..") != std::string::npos ||
      !is_route_file(file)) {
    return false;
  }
  return st_.remove(path);
}

std::optional<Course> RouteLibrary::load(const std::string& path) {
  const auto bytes = st_.read(path);
  if (!bytes) return std::nullopt;
  const std::size_t slash = path.rfind('/');
  return parse_course(*bytes, stem(slash == std::string::npos ? path : path.substr(slash + 1)));
}

std::optional<std::string> RouteLibrary::save_new(std::string_view name, CourseFormat f,
                                                  std::span<const std::uint8_t> bytes) {
  static std::mutex mu;
  const std::lock_guard<std::mutex> lock(mu);
  std::string path = unique_path(name, f);
  if (!st_.write_atomic(path, bytes)) return std::nullopt;
  return path;
}

std::string RouteLibrary::unique_path(std::string_view name, CourseFormat f) {
  std::string base;
  for (char c : name) {
    const auto u = static_cast<unsigned char>(c);
    if (u < 0x80 && (std::isalnum(u) || c == '-' || c == '_')) base += c;
    if (c == ' ') base += '_';
  }
  const std::size_t first = base.find_first_not_of('_');
  base = first == std::string::npos ? std::string() : base.substr(first);
  while (!base.empty() && base.back() == '_') base.pop_back();
  if (base.size() > kMaxNameChars) base.resize(kMaxNameChars);
  if (base.empty()) base = "route";

  const std::string ext = "." + std::string(course_extension(f));
  std::string path = std::string(kDir) + "/" + base + ext;
  for (int n = 2; st_.exists(path); ++n) {
    path = std::string(kDir) + "/" + base + "-" + std::to_string(n) + ext;
  }
  return path;
}

}  // namespace hog
