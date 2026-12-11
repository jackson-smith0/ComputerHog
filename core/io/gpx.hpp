#pragma once

#include <optional>
#include <string_view>
#include <vector>

#include "core/util/geo.hpp"

namespace hog {

// One recorded point of a GPX track, with the sensor values Garmin and Strava exports carry.
struct TrackPoint {
  double utc_s = 0;
  LatLon pos{0, 0};
  std::optional<float> ele_m;
  std::optional<int> hr;
  std::optional<int> cad;
  std::optional<int> power;
  std::optional<float> temp_c;
};

// Parses "YYYY-MM-DDTHH:MM:SS[.fff]Z" to seconds since the Unix epoch.
std::optional<double> parse_iso8601_utc(std::string_view text);

// Reads every trkpt of every trkseg. Points without <time> are dropped. Returns an empty
// vector when the XML is malformed or has no <gpx> root.
std::vector<TrackPoint> parse_gpx_track(std::string_view xml);

}  // namespace hog
