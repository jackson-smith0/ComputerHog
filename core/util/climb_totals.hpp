#pragma once

#include <span>

namespace hog {

struct ClimbTotals {
  float ascent_m = 0;
  float descent_m = 0;
};

// Ascent and descent of an altitude series with 2 m hysteresis, which keeps GNSS and file
// noise out of the totals.
ClimbTotals climb_totals(std::span<const float> alts);

}  // namespace hog
