#include "core/nav/polyline.hpp"

#include <algorithm>
#include <cmath>

namespace hog {

LocalFrame::LocalFrame(LatLon origin) : origin_(origin) {
  constexpr double kDeg = 3.14159265358979323846 / 180.0;
  m_per_deg_lat_ = kEarthRadiusM * kDeg;
  m_per_deg_lon_ = kEarthRadiusM * kDeg * std::cos(origin.lat_deg * kDeg);
}

XY LocalFrame::to_xy(LatLon p) const {
  return {(p.lon_deg - origin_.lon_deg) * m_per_deg_lon_, (p.lat_deg - origin_.lat_deg) * m_per_deg_lat_};
}

LatLon LocalFrame::to_latlon(XY p) const {
  return {origin_.lat_deg + p.y / m_per_deg_lat_, origin_.lon_deg + p.x / m_per_deg_lon_};
}

SegmentHit nearest_on_segment(XY a, XY b, XY p) {
  const double dx = b.x - a.x, dy = b.y - a.y;
  const double len2 = dx * dx + dy * dy;
  double t = 0;
  if (len2 > 0) t = std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / len2, 0.0, 1.0);
  SegmentHit h;
  h.t = t;
  h.at = {a.x + dx * t, a.y + dy * t};
  h.dist_m = std::hypot(p.x - h.at.x, p.y - h.at.y);
  return h;
}

std::vector<std::size_t> douglas_peucker(const std::vector<XY>& pts, double tolerance_m) {
  const std::size_t n = pts.size();
  if (n <= 2) {
    std::vector<std::size_t> all(n);
    for (std::size_t i = 0; i < n; ++i) all[i] = i;
    return all;
  }
  std::vector<bool> keep(n, false);
  keep[0] = keep[n - 1] = true;
  // Explicit stack: no recursion depth limits on long routes.
  std::vector<std::pair<std::size_t, std::size_t>> stack = {{0, n - 1}};
  while (!stack.empty()) {
    const auto [a, b] = stack.back();
    stack.pop_back();
    double worst = -1;
    std::size_t idx = a;
    for (std::size_t i = a + 1; i < b; ++i) {
      const double d = nearest_on_segment(pts[a], pts[b], pts[i]).dist_m;
      if (d > worst) {
        worst = d;
        idx = i;
      }
    }
    if (worst > tolerance_m) {
      keep[idx] = true;
      stack.push_back({a, idx});
      stack.push_back({idx, b});
    }
  }
  std::vector<std::size_t> out;
  for (std::size_t i = 0; i < n; ++i) {
    if (keep[i]) out.push_back(i);
  }
  return out;
}

}  // namespace hog
