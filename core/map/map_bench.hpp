#pragma once

#include <cstdint>
#include <functional>
#include <span>

#include "core/map/map_renderer.hpp"
#include "core/map/map_source.hpp"

// Times street map drawing on a fixed set of Massachusetts views (Boston streets, the harbour
// coast, parks), the way the map page draws them, so the device can report how long a redraw
// takes with a real map. Each view is drawn twice: cold (nothing cached, read from the file)
// and warm (the tiles already decoded in memory, as while riding through them).
namespace hog {

struct MapBenchView {
  const char* name;
  LatLon center;
  float heading_deg;
  double span_m;  // map page span: route distance from the rider to the top of the view
};

struct MapBenchResult {
  const MapBenchView* view;
  std::uint32_t cold_us, warm_us;
  MapRenderStats stats;
};

// The views timed on the unit.
std::span<const MapBenchView> map_bench_views();

// Draws every view into a map page sized canvas (dark theme), timing each with `now_us`, and
// hands each result to `report`.
void run_map_bench(MapSource& src, std::span<const MapBenchView> views,
                   const std::function<std::uint64_t()>& now_us,
                   const std::function<void(const MapBenchResult&)>& report);

}  // namespace hog
