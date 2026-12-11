#pragma once

#include <cstddef>
#include <vector>

#include "core/util/geo.hpp"

namespace hog {

struct XY {
  double x = 0;  // metres east
  double y = 0;  // metres north
};

// Equirectangular projection around an origin. Good to well under 1 m over a 100 km route.
class LocalFrame {
 public:
  LocalFrame() = default;
  explicit LocalFrame(LatLon origin);
  XY to_xy(LatLon p) const;
  LatLon to_latlon(XY p) const;

 private:
  LatLon origin_{0, 0};
  double m_per_deg_lat_ = 0;
  double m_per_deg_lon_ = 0;
};

struct SegmentHit {
  std::size_t seg = 0;  // segment from point seg to seg + 1
  double t = 0;         // 0..1 along the segment
  double dist_m = 0;    // from the query point to the hit
  XY at;
};

// Nearest point on segment a-b to p.
SegmentHit nearest_on_segment(XY a, XY b, XY p);

// Indices of the points kept by Douglas-Peucker with `tolerance_m`. Always keeps the ends.
std::vector<std::size_t> douglas_peucker(const std::vector<XY>& pts, double tolerance_m);

}  // namespace hog
