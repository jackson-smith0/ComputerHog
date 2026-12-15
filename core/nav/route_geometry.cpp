#include "core/nav/route_geometry.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

#include "core/nav/climbs.hpp"
#include "core/nav/polyline.hpp"

namespace hog {
namespace {

constexpr double kPi = 3.14159265358979;
constexpr std::size_t kMaxPartPoints = 400;
constexpr int kMarginPx = 20;
constexpr double kNearTurnM = 300;
constexpr double kMinSpanM = 300;
constexpr double kMaxSpanM = 2000;

struct Projector {
  LocalFrame frame;
  double sin_h, cos_h, scale;
  double cx, cy;

  ScreenPoint operator()(LatLon p) const {
    const XY q = frame.to_xy(p);
    const double fwd = q.x * sin_h + q.y * cos_h;
    const double right = q.x * cos_h - q.y * sin_h;
    return {static_cast<int>(std::lround(cx + right * scale)),
            static_cast<int>(std::lround(cy - fwd * scale))};
  }
};

bool on_screen(ScreenPoint p, int w, int h) {
  return p.x >= -kMarginPx && p.x <= w + kMarginPx && p.y >= -kMarginPx && p.y <= h + kMarginPx;
}

// Keeps the first and last point and evenly spaced ones between.
void thin(std::vector<ScreenPoint>& pts) {
  if (pts.size() <= kMaxPartPoints) return;
  std::vector<ScreenPoint> out;
  out.reserve(kMaxPartPoints);
  const double step = static_cast<double>(pts.size() - 1) / (kMaxPartPoints - 1);
  for (std::size_t i = 0; i < kMaxPartPoints; ++i) {
    out.push_back(pts[static_cast<std::size_t>(std::lround(static_cast<double>(i) * step))]);
  }
  pts = std::move(out);
}

// Index of the first point at or beyond `along_m`.
std::size_t first_at_or_after(const Course& c, double along_m) {
  const auto it = std::lower_bound(c.pts.begin(), c.pts.end(), along_m,
                                   [](const CoursePoint& p, double d) { return p.dist_m < d; });
  return static_cast<std::size_t>(it - c.pts.begin());
}

}  // namespace

LatLon point_at(const Course& c, double along_m) {
  if (c.pts.empty()) return {0, 0};
  const std::size_t i = first_at_or_after(c, along_m);
  if (i == 0) return c.pts.front().pos;
  if (i >= c.pts.size()) return c.pts.back().pos;
  const CoursePoint& a = c.pts[i - 1];
  const CoursePoint& b = c.pts[i];
  const double seg = b.dist_m - a.dist_m;
  const double t = seg > 0 ? (along_m - a.dist_m) / seg : 0;
  return {a.pos.lat_deg + (b.pos.lat_deg - a.pos.lat_deg) * t,
          a.pos.lon_deg + (b.pos.lon_deg - a.pos.lon_deg) * t};
}

MapGeometry map_geometry(const Course& c, LatLon rider, float heading_deg, double along_m,
                         double ahead_m, int w, int h) {
  MapGeometry g;
  if (c.pts.size() < 2 || ahead_m <= 0 || w <= 0 || h <= 0) return g;
  const double a = heading_deg * kPi / 180.0;
  const double rider_y = 3.0 * h / 4.0;
  const Projector proj{LocalFrame(rider), std::sin(a), std::cos(a), rider_y / ahead_m, w / 2.0, rider_y};

  const ScreenPoint here = proj(point_at(c, along_m));
  const std::size_t i0 = first_at_or_after(c, along_m);

  g.ahead.push_back(here);
  for (std::size_t i = i0; i < c.pts.size(); ++i) {
    const ScreenPoint p = proj(c.pts[i].pos);
    g.ahead.push_back(p);
    if (!on_screen(p, w, h)) break;
  }
  g.ridden.push_back(here);
  for (std::size_t i = i0; i-- > 0;) {
    const ScreenPoint p = proj(c.pts[i].pos);
    g.ridden.push_back(p);
    if (!on_screen(p, w, h)) break;
  }
  thin(g.ahead);
  thin(g.ridden);

  for (const Cue& cue : c.cues) {
    if (cue.dist_m < along_m) continue;
    const ScreenPoint p = proj(point_at(c, cue.dist_m));
    if (on_screen(p, w, h)) g.next_cue = p;
    break;
  }
  return g;
}

double choose_map_span(std::optional<double> turn_distance_m, std::optional<float> speed_mps) {
  if (turn_distance_m && *turn_distance_m <= kNearTurnM) return kMinSpanM;
  if (!speed_mps) return kMinSpanM;
  // Fixed steps, so the street map under the route redraws only when the step changes.
  constexpr double kSteps[] = {300, 400, 500, 600, 800, 1000, 1250, 1600, 2000};
  const double want = std::clamp(static_cast<double>(*speed_mps) * 60.0, kMinSpanM, kMaxSpanM);
  double best = kSteps[0];
  for (double s : kSteps) {
    if (std::abs(s - want) < std::abs(best - want)) best = s;
  }
  return best;
}

std::vector<float> sample_profile(const Course& c, double from_m, double to_m, int columns) {
  std::vector<float> out;
  if (!c.has_elevation || columns <= 0) return out;
  out.reserve(static_cast<std::size_t>(columns));
  for (int i = 0; i < columns; ++i) {
    const double d = columns == 1 ? from_m : from_m + (to_m - from_m) * i / (columns - 1);
    out.push_back(elevation_at(c, d).value_or(0.f));
  }
  return out;
}

}  // namespace hog
