#pragma once

#include <optional>
#include <string>
#include <vector>

#include "core/nav/course.hpp"
#include "core/nav/route_library.hpp"

// What the route list and route details show about a route without following it: its outline,
// how far the rider is from it, and the order of the list.
namespace hog {

// `n` points evenly spaced along the route (start and end included), for a small drawing.
// Fewer when the route has fewer points; empty for an empty route.
std::vector<LatLon> route_outline(const Course& c, int n);

struct NearestOnRoute {
  double off_m = 0;    // from the rider to the nearest point of the route
  double along_m = 0;  // how far along the route that point is
  LatLon at{0, 0};
};
// The point of the route nearest to `p`; nullopt for a route with fewer than two points.
std::optional<NearestOnRoute> nearest_on_route(const Course& c, LatLon p);

// From this far from a route the rider is asked how to start it (go to the start, join the
// nearest point, or just start).
inline constexpr double kAskHowToStartM = 200;
// A lead-in (to the start or to the nearest point) ends this close to its target.
inline constexpr double kLeadInArriveM = 40;

// The route being followed first, then the rest by distance from `here` to their start, or in
// their order (by name) without a position; unreadable routes and routes with no start last.
// Stable.
void order_routes(std::vector<RouteEntry>& routes, std::optional<LatLon> here,
                  const std::string& active_path);

}  // namespace hog
