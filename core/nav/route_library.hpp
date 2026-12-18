#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/nav/course.hpp"
#include "hal/storage.hpp"

namespace hog {

struct RouteEntry {
  std::string path;  // e.g. "routes/Big_Loop.gpx"
  std::string name;  // from the file, else the file name without its extension
  double length_m = 0;
  float ascent_m = 0;
  bool readable = false;
  std::optional<LatLon> start;  // the first point, for "3.2 km away"
  std::vector<LatLon> outline;  // a few points along it, for the small drawing in the list
};

// The routes the rider can follow: GPX, TCX and FIT files in the routes/ folder.
class RouteLibrary {
 public:
  static constexpr const char* kDir = "routes";

  explicit RouteLibrary(Storage& st) : st_(st) {}

  // Every route file, sorted by name with case ignored. Files that can't be read are listed
  // with readable = false so the rider sees them.
  std::vector<RouteEntry> list();
  // How many route files there are, without reading them.
  std::size_t count();
  // Deletes a route file. Only paths under routes/ with a route extension; false otherwise or
  // when the storage refuses.
  bool remove(const std::string& path);
  std::optional<Course> load(const std::string& path);
  // A safe path under routes/ for a received file that never overwrites one: ASCII letters,
  // digits, '-' and '_' kept, spaces become '_', everything else is dropped, '_' trimmed from
  // both ends, at most 40 characters, "route" if nothing is left, then "-2", "-3" ... before
  // the extension while the name is taken.
  std::string unique_path(std::string_view name, CourseFormat f);
  // Saves `bytes` as a new route under unique_path(name, f) and returns its path (nullopt if
  // the write failed). Choosing the name and writing are one step, under a lock shared by every
  // RouteLibrary, so the phone link and the Ride with GPS sync (another task) never pick the
  // same free name.
  std::optional<std::string> save_new(std::string_view name, CourseFormat f, std::span<const std::uint8_t> bytes);

 private:
  Storage& st_;
};

std::string_view course_extension(CourseFormat f);  // "gpx", "tcx", "fit"

}  // namespace hog
