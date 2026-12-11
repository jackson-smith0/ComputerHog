#pragma once

#include <vector>

#include "core/nav/course.hpp"

namespace hog {

// Turns found from the route shape, plus a finish cue at the end. A vertex of the line
// simplified to 5 m is a turn when the bearing over the 30 m after it differs from the 30 m
// before it by 35 degrees or more: slight under 60, sharp over 135, u-turn over 165. Turns
// within 40 m of each other merge into one, over at most 80 m.
std::vector<Cue> compute_cues(const std::vector<CoursePoint>& pts);

// Adds the turns from compute_cues when the file gave none (keeping any places it gave, such
// as water). Does nothing the second time.
void ensure_cues(Course& c);

}  // namespace hog
