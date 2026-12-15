#pragma once

#include <cstdint>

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
  // The same for a point in microdegrees, in float: the fast path for map files.
  MapPoint project_e6(std::int32_t lat, std::int32_t lon) const {
    const float dlat = static_cast<float>(lat - lat0_), dlon = static_cast<float>(lon - lon0_);
    return {ox_ + dlon * xlon_ + dlat * xlat_, oy_ + dlon * ylon_ + dlat * ylat_};
  }
  LatLon unproject(MapPoint p) const;
  // A box holding everything visible in a w x h screen, plus `margin_px` around it.
  GeoBox visible_box(int w, int h, int margin_px = 0) const;

  double px_per_m() const { return scale_; }
  double m_per_px() const { return 1.0 / scale_; }

 private:
  LocalFrame frame_;
  double sin_h_, cos_h_, scale_, cx_, cy_;
  // project_e6(): the centre rounded to microdegrees, the screen point of that rounded centre,
  // and pixels per microdegree of latitude and longitude along x and y.
  std::int32_t lat0_ = 0, lon0_ = 0;
  float ox_ = 0, oy_ = 0, xlat_ = 0, xlon_ = 0, ylat_ = 0, ylon_ = 0;
};

}  // namespace hog
