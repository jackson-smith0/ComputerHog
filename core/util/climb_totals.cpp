#include "core/util/climb_totals.hpp"

namespace hog {

ClimbTotals climb_totals(std::span<const float> alts) {
  ClimbTotals t;
  if (alts.empty()) return t;
  float ref = alts.front();
  for (const float a : alts) {
    const float diff = a - ref;
    if (diff >= 2.f) {
      t.ascent_m += diff;
      ref = a;
    } else if (diff <= -2.f) {
      t.descent_m -= diff;
      ref = a;
    }
  }
  return t;
}

}  // namespace hog
