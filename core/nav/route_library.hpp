#pragma once

#include <optional>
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
};

// The routes the rider can follow: GPX, TCX and FIT files in the routes/ folder.
class RouteLibrary {
 public:
  static constexpr const char* kDir = "routes";

  explicit RouteLibrary(Storage& st) : st_(st) {}

  // Every route file, sorted by name with case ignored. Files that can't be read are listed
  // with readable = false so the rider sees them.
  std::vector<RouteEntry> list();
  std::optional<Course> load(const std::string& path);
  // A safe path under routes/ for a received file that never overwrites one: ASCII letters,
  // digits, '-' and '_' kept, spaces become '_', everything else is dropped, '_' trimmed from
  // both ends, at most 40 characters, "route" if nothing is left, then "-2", "-3" ... before
  // the extension while the name is taken.
  std::string unique_path(std::string_view name, CourseFormat f);

 private:
  Storage& st_;
};

std::string_view course_extension(CourseFormat f);  // "gpx", "tcx", "fit"

}  // namespace hog
