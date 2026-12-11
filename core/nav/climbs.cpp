#include "core/nav/climbs.hpp"

#include <algorithm>

namespace hog {
namespace {

constexpr double kMinLengthM = 500;
constexpr float kMinGradePct = 3;
constexpr float kMinGainM = 15;
constexpr float kMergeDipM = 10;
constexpr float kStartSlackM = 1;  // a climb starts where it has risen this much from its low point
constexpr double kStepM = 10;

}  // namespace

std::optional<float> elevation_at(const Course& c, double d) {
  if (!c.has_elevation || c.pts.empty()) return std::nullopt;
  const auto it = std::lower_bound(c.pts.begin(), c.pts.end(), d,
                                   [](const CoursePoint& p, double v) { return p.dist_m < v; });
  auto value = [&](std::size_t i) -> std::optional<float> {
    // Nearest point with elevation, searching outwards.
    for (std::size_t k = 0; k < c.pts.size(); ++k) {
      if (i >= k && c.pts[i - k].ele_m) return c.pts[i - k].ele_m;
      if (i + k < c.pts.size() && c.pts[i + k].ele_m) return c.pts[i + k].ele_m;
    }
    return std::nullopt;
  };
  if (it == c.pts.begin()) return value(0);
  if (it == c.pts.end()) return value(c.pts.size() - 1);
  const std::size_t i = static_cast<std::size_t>(it - c.pts.begin());
  const auto a = value(i - 1), b = value(i);
  if (!a || !b) return a ? a : b;
  const double seg = c.pts[i].dist_m - c.pts[i - 1].dist_m;
  const double t = seg > 0 ? (d - c.pts[i - 1].dist_m) / seg : 0;
  return static_cast<float>(*a + (*b - *a) * t);
}

std::vector<Climb> find_climbs(const Course& c) {
  std::vector<Climb> out;
  if (!c.has_elevation || c.pts.size() < 2) return out;
  // Resample every 10 m so point spacing in the file doesn't matter.
  std::vector<float> e;
  for (double d = 0; d <= c.length_m(); d += kStepM) e.push_back(*elevation_at(c, d));
  const std::size_t n = e.size();

  auto consider = [&](std::size_t lo, std::size_t hi) {
    // Start where the rise begins, not at the far end of a flat stretch before it.
    std::size_t s = lo;
    while (s + 1 < hi && e[s + 1] - e[lo] < kStartSlackM) ++s;
    const double len = static_cast<double>(hi - s) * kStepM;
    const float gain = e[hi] - e[s];
    if (len < kMinLengthM || gain < kMinGainM) return;
    const float grade = static_cast<float>(gain / len * 100.0);
    if (grade < kMinGradePct) return;
    out.push_back({static_cast<double>(s) * kStepM, static_cast<double>(hi) * kStepM, gain, grade});
  };

  std::size_t low = 0, high = 0;
  for (std::size_t i = 1; i < n; ++i) {
    if (e[i] > e[high]) {
      high = i;
    } else if (e[high] - e[i] >= kMergeDipM) {
      // Dropped too far below the top: the climb (if any) ended at `high`.
      if (high > low) consider(low, high);
      low = high = i;
    }
    if (e[i] <= e[low]) low = high = i;  // a new low point (the latest one on a flat)
  }
  if (high > low) consider(low, high);
  return out;
}

int grade_band(float g) {
  if (g < 4.f) return 0;
  if (g < 7.f) return 1;
  if (g <= 10.f) return 2;
  return 3;
}

}  // namespace hog
