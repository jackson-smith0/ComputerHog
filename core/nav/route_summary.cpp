#include "core/nav/route_summary.hpp"

#include <algorithm>
#include <cmath>

#include "core/nav/polyline.hpp"

namespace hog {

std::vector<LatLon> route_outline(const Course& c, int n) {
  std::vector<LatLon> out;
  if (c.pts.empty() || n < 2) return out;
  if (static_cast<int>(c.pts.size()) <= n) {
    for (const CoursePoint& p : c.pts) out.push_back(p.pos);
    return out;
  }
  const double total = c.pts.back().dist_m;
  std::size_t i = 0;
  for (int k = 0; k < n; ++k) {
    const double want = total * k / (n - 1);
    while (i + 1 < c.pts.size() && c.pts[i + 1].dist_m < want) ++i;
    if (i + 1 >= c.pts.size()) {
      out.push_back(c.pts.back().pos);
      continue;
    }
    const CoursePoint& a = c.pts[i];
    const CoursePoint& b = c.pts[i + 1];
    const double span = b.dist_m - a.dist_m;
    const double t = span > 0 ? std::clamp((want - a.dist_m) / span, 0.0, 1.0) : 0.0;
    out.push_back({a.pos.lat_deg + (b.pos.lat_deg - a.pos.lat_deg) * t,
                   a.pos.lon_deg + (b.pos.lon_deg - a.pos.lon_deg) * t});
  }
  return out;
}

std::optional<NearestOnRoute> nearest_on_route(const Course& c, LatLon p) {
  if (c.pts.size() < 2) return std::nullopt;
  const LocalFrame frame{p};
  const XY q{0, 0};
  NearestOnRoute best;
  best.off_m = 1e300;
  XY a = frame.to_xy(c.pts[0].pos);
  for (std::size_t i = 0; i + 1 < c.pts.size(); ++i) {
    const XY b = frame.to_xy(c.pts[i + 1].pos);
    const SegmentHit h = nearest_on_segment(a, b, q);
    if (h.dist_m < best.off_m) {
      best.off_m = h.dist_m;
      best.along_m = c.pts[i].dist_m + (c.pts[i + 1].dist_m - c.pts[i].dist_m) * h.t;
      best.at = frame.to_latlon(h.at);
    }
    a = b;
  }
  return best;
}

void order_routes(std::vector<RouteEntry>& routes, std::optional<LatLon> here,
                  const std::string& active_path) {
  auto rank = [&](const RouteEntry& e) {
    if (!active_path.empty() && e.path == active_path) return -1.0;
    if (!here) return 0.0;
    if (!e.readable || !e.start) return 1e300;
    return haversine_m(*here, *e.start);
  };
  std::stable_sort(routes.begin(), routes.end(),
                   [&](const RouteEntry& a, const RouteEntry& b) { return rank(a) < rank(b); });
}

}  // namespace hog
