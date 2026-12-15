#include "core/map/map_bench.hpp"

#include <vector>

#include "core/map/map_camera.hpp"
#include "core/map/raster.hpp"

namespace hog {
namespace {

// The map page on the unit: a 240 x 230 view with the rider three quarters down, drawn into a
// canvas with a 16 px margin on each side (ui/map_layer.cpp).
constexpr int kViewW = 240, kViewH = 230, kMargin = 16;
constexpr int kCanvasW = kViewW + 2 * kMargin, kCanvasH = kViewH + 2 * kMargin;

constexpr MapBenchView kViews[] = {
    {"Boston core 300 m", {42.3555, -71.0605}, 0, 300},
    {"Boston core 800 m", {42.3555, -71.0605}, 0, 800},
    {"Back Bay 45 deg 500 m", {42.3505, -71.0810}, 45, 500},
    {"Cambridge 1250 m", {42.3736, -71.1097}, 300, 1250},
    {"Boston Harbor 2 km", {42.3400, -71.0200}, 90, 2000},
    {"Blue Hills 2 km", {42.2120, -71.1140}, 180, 2000},
    {"Cape Cod coast 2 km", {41.6700, -69.9600}, 30, 2000},
};

}  // namespace

std::span<const MapBenchView> map_bench_views() { return kViews; }

void run_map_bench(MapSource& src, std::span<const MapBenchView> views,
                   const std::function<std::uint64_t()>& now_us,
                   const std::function<void(const MapBenchResult&)>& report) {
  std::vector<std::uint16_t> px(static_cast<std::size_t>(kCanvasW) * kCanvasH);
  Canvas565 canvas(px.data(), kCanvasW, kCanvasH);
  MapRenderer renderer;
  const double cy = 3.0 * kViewH / 4.0;
  for (const MapBenchView& v : views) {
    const MapCamera cam(v.center, v.heading_deg, cy / v.span_m, kViewW / 2.0 + kMargin, cy + kMargin);
    MapBenchResult r{&v, 0, 0, {}};
    src.drop_cache();  // cold: read from the file
    std::uint64_t t0 = now_us();
    renderer.render(src, cam, canvas, true);
    r.cold_us = static_cast<std::uint32_t>(now_us() - t0);
    t0 = now_us();
    r.stats = renderer.render(src, cam, canvas, true);
    r.warm_us = static_cast<std::uint32_t>(now_us() - t0);
    report(r);
  }
}

}  // namespace hog
