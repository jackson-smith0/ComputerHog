#include "core/map/map_reuse.hpp"

#include <cmath>

#include "core/map/map_camera.hpp"

namespace hog {

MapReuse map_reuse(const std::optional<MapFrame>& drawn, const MapFrame& now, double cx, double cy,
                   float max_shift_px, float max_turn_deg) {
  if (!drawn || drawn->dark != now.dark || drawn->px_per_m != now.px_per_m) return {true, 0, 0};
  float turn = std::fmod(std::abs(drawn->heading_deg - now.heading_deg), 360.0f);
  if (turn > 180) turn = 360 - turn;
  if (turn > max_turn_deg) return {true, 0, 0};
  // Where the old image's centre point lies on screen now.
  const MapCamera cam(now.center, now.heading_deg, now.px_per_m, cx, cy);
  const MapPoint p = cam.project(drawn->center);
  const float dx = static_cast<float>(p.x - cx), dy = static_cast<float>(p.y - cy);
  if (std::hypot(dx, dy) > max_shift_px) return {true, 0, 0};
  return {false, dx, dy};
}

float steady_heading(std::optional<float> shown, float course_deg, float hold_deg) {
  if (!shown) return course_deg;
  float d = std::fmod(course_deg - *shown, 360.0f);
  if (d > 180) d -= 360;
  if (d < -180) d += 360;
  return std::fabs(d) > hold_deg ? course_deg : *shown;
}

}  // namespace hog
