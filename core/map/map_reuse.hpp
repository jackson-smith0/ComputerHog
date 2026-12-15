#pragma once

#include <optional>

#include "core/util/geo.hpp"

// When the map under the route has to be drawn again. Drawing takes tens of milliseconds on
// the device, so between redraws the last image is moved with the rider instead.
namespace hog {

struct MapFrame {
  LatLon center;       // the point under the rider
  float heading_deg;   // up on screen
  double px_per_m;
  bool dark;
};

struct MapReuse {
  bool redraw;    // draw again for `now`
  float dx, dy;   // otherwise: move the last image by this much
};

// `drawn` is the frame of the image on screen, if any; (cx, cy) the rider's spot. Redraws when
// the scale or theme changed, the heading turned more than `max_turn_deg`, or the image would
// move more than `max_shift_px`.
MapReuse map_reuse(const std::optional<MapFrame>& drawn, const MapFrame& now, double cx, double cy,
                   float max_shift_px, float max_turn_deg);

// The heading the map page turns to. GNSS course wobbles by a few degrees every second, which
// would redraw the streets on every fix and twist them against the route line between redraws.
// The shown heading stays put until the course moves more than `hold_deg` from it, then jumps
// to the course; the route line and the streets both use it.
float steady_heading(std::optional<float> shown, float course_deg, float hold_deg);

}  // namespace hog
