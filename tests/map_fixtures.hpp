#pragma once

#include <string>

#include "core/map/map_source.hpp"
#include "core/map/raster.hpp"
#include "core/util/geo.hpp"

// A made-up town for the map tests, in metres east (x) and north (y) of kTownOrigin: a street
// grid with Main St (x = 0) and Oak Ave (y = -330) as major roads, Elm St at y = 220, a river
// winding west to east around y = 470 with a cycle trail on its south bank, a park between
// x = 150..450 north of Elm St, and curved streets in the south east. It matches the map
// mockups' town.
namespace mapfix {

inline constexpr hog::LatLon kTownOrigin{42.36, -71.06};

hog::LatLon at(double x_m, double y_m);
double river_y(double x_m);
void build_town(hog::MemoryMapSource& m);

// Writes the canvas as a 24-bit BMP, for looking at a render by eye.
bool write_bmp(const std::string& path, const hog::Canvas565& c);

}  // namespace mapfix
