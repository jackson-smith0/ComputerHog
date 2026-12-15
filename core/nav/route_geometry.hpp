#pragma once

#include <optional>
#include <vector>

#include "core/nav/course.hpp"

// Pure maths for the route pages: what part of the route is on screen and where.
namespace hog {

struct ScreenPoint {
  int x, y;
};

// Route points within the view, rotated so `heading_deg` points up, with the rider at
// (w/2, 3h/4) and `ahead_m` metres from the rider to the top edge. Starts at the route point `along_m` and follows
// the route back (ridden) and forward (ahead) until it leaves the view, keeping the first
// point outside so the line reaches the edge. At most 400 points per part.
struct MapGeometry {
  std::vector<ScreenPoint> ridden, ahead;
  std::optional<ScreenPoint> next_cue;  // the first cue ahead, when it is on screen
};
MapGeometry map_geometry(const Course& c, LatLon rider, float heading_deg, double along_m,
                         double ahead_m, int w, int h);

// How far ahead the map shows: 300 m within 300 m of a turn, otherwise about a minute of
// riding, clamp(speed * 60, 300, 2000) rounded to the nearest of 300, 400, 500, 600, 800, 1000,
// 1250, 1600 and 2000 m.
double choose_map_span(std::optional<double> turn_distance_m, std::optional<float> speed_mps);

// The profile sampled to `columns` heights evenly from `from_m` to `to_m`; empty without
// elevation.
std::vector<float> sample_profile(const Course& c, double from_m, double to_m, int columns);

// The route point `along_m` metres from the start, interpolated.
LatLon point_at(const Course& c, double along_m);

}  // namespace hog
