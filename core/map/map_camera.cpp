#include "core/map/map_camera.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace hog {

MapCamera::MapCamera(LatLon center, float heading_deg, double px_per_m, double cx, double cy)
    : frame_(center), scale_(px_per_m > 0 ? px_per_m : 1), cx_(cx), cy_(cy) {
  const double a = heading_deg * 3.14159265358979 / 180.0;
  sin_h_ = std::sin(a);
  cos_h_ = std::cos(a);
  // project() is linear in latitude and longitude (LocalFrame), so in microdegrees it is
  // screen = origin + dlon * (xlon, ylon) + dlat * (xlat, ylat).
  const XY one_lat = frame_.to_xy({center.lat_deg + 1e-6, center.lon_deg});
  const XY one_lon = frame_.to_xy({center.lat_deg, center.lon_deg + 1e-6});
  auto screen = [&](XY q) {
    return std::pair{(q.x * cos_h_ - q.y * sin_h_) * scale_, -(q.x * sin_h_ + q.y * cos_h_) * scale_};
  };
  const auto [xlat, ylat] = screen(one_lat);
  const auto [xlon, ylon] = screen(one_lon);
  xlat_ = static_cast<float>(xlat);
  ylat_ = static_cast<float>(ylat);
  xlon_ = static_cast<float>(xlon);
  ylon_ = static_cast<float>(ylon);
  lat0_ = static_cast<std::int32_t>(std::lround(center.lat_deg * 1e6));
  lon0_ = static_cast<std::int32_t>(std::lround(center.lon_deg * 1e6));
  const MapPoint o = project({lat0_ / 1e6, lon0_ / 1e6});
  ox_ = o.x;
  oy_ = o.y;
}

MapPoint MapCamera::project(LatLon p) const {
  const XY q = frame_.to_xy(p);
  const double fwd = q.x * sin_h_ + q.y * cos_h_;
  const double right = q.x * cos_h_ - q.y * sin_h_;
  return {static_cast<float>(cx_ + right * scale_), static_cast<float>(cy_ - fwd * scale_)};
}

LatLon MapCamera::unproject(MapPoint p) const {
  const double right = (p.x - cx_) / scale_;
  const double fwd = (cy_ - p.y) / scale_;
  // Inverse of the rotation in project().
  const XY q{right * cos_h_ + fwd * sin_h_, fwd * cos_h_ - right * sin_h_};
  return frame_.to_latlon(q);
}

GeoBox MapCamera::visible_box(int w, int h, int margin_px) const {
  const float m = static_cast<float>(margin_px);
  const MapPoint corners[4] = {{-m, -m}, {w + m, -m}, {-m, h + m}, {w + m, h + m}};
  GeoBox b;
  for (int i = 0; i < 4; ++i) {
    const LatLon c = unproject(corners[i]);
    if (i == 0) {
      b = {c.lat_deg, c.lon_deg, c.lat_deg, c.lon_deg};
      continue;
    }
    b.min_lat = std::min(b.min_lat, c.lat_deg);
    b.max_lat = std::max(b.max_lat, c.lat_deg);
    b.min_lon = std::min(b.min_lon, c.lon_deg);
    b.max_lon = std::max(b.max_lon, c.lon_deg);
  }
  return b;
}

}  // namespace hog
