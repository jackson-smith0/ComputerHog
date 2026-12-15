#pragma once

#include "core/map/map_source.hpp"
#include "core/nav/polyline.hpp"
#include "core/util/geo.hpp"

// Where the map is looking: the point under (cx, cy), which way is up and the scale. Uses the
// same projection as map_geometry() (route_geometry.hpp), so the route line drawn from that
// lands on the same streets.
namespace hog {

struct MapPoint {
  float x, y;
};

class MapCamera {
 public:
  // `heading_deg` is the compass direction shown pointing up: 0 = north up.
  MapCamera(LatLon center, float heading_deg, double px_per_m, double cx, double cy);

  MapPoint project(LatLon p) const;
  LatLon unproject(MapPoint p) const;
  // A box holding everything visible in a w x h screen, plus `margin_px` around it.
  GeoBox visible_box(int w, int h, int margin_px = 0) const;

  double px_per_m() const { return scale_; }
  double m_per_px() const { return 1.0 / scale_; }

 private:
  LocalFrame frame_;
  double sin_h_, cos_h_, scale_, cx_, cy_;
};

}  // namespace hog
