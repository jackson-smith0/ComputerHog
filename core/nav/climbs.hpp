#pragma once

#include <vector>

#include "core/nav/course.hpp"

namespace hog {

struct Climb {
  double start_m = 0;
  double end_m = 0;  // the top
  float gain_m = 0;
  float avg_grade_pct = 0;
};

// Climbs on the course profile: at least 500 m long, 3% average and 15 m gain; dips under
// 10 m inside a climb are merged into it. Empty without elevation.
std::vector<Climb> find_climbs(const Course& c);

// Colour band for a gradient: 0 green (under 4%), 1 yellow (4 to 7), 2 orange (7 to 10),
// 3 red (over 10).
int grade_band(float grade_pct);

// Elevation at a distance along the course, interpolated; nothing without elevation.
std::optional<float> elevation_at(const Course& c, double along_m);

}  // namespace hog
