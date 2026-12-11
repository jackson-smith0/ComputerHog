#pragma once

namespace hog {

struct LatLon {
  double lat_deg;
  double lon_deg;
};

// Mean Earth radius used for every distance computation in the project.
inline constexpr double kEarthRadiusM = 6371008.8;

double haversine_m(LatLon a, LatLon b);

// Initial great-circle bearing from a to b, in [0, 360).
double initial_bearing_deg(LatLon a, LatLon b);

// Point `meters` north of p along its meridian (negative moves south).
LatLon offset_north_m(LatLon p, double meters);

}  // namespace hog
