#pragma once

#include <cstdint>

#include "core/map/map_feature.hpp"

// How each map feature looks, in the dark and light themes. Colours are 0xRRGGBB; the core
// does not depend on LVGL.
namespace hog {

// Drawing passes, back to front.
enum class MapPass : std::uint8_t {
  kAreas,      // parks, woods, water areas
  kWaterways,  // rivers, streams
  kCasings,    // outlines of roads (light theme only)
  kMinor,      // tracks, paths, footways, service and residential roads
  kCycleways,
  kMajor,  // tertiary and up
  kCount
};

struct FeatureStyle {
  std::uint32_t color = 0;
  std::uint32_t casing = 0;  // 0 = no casing
  float width_m = 0;         // drawn width at street zoom, clamped to [min_px, max_px]
  float min_px = 1;
  float max_px = 1;
  float max_m_per_px = 0;  // not drawn when zoomed out further than this; 0 = always
  bool dashed = false;
  MapPass pass = MapPass::kMinor;
  std::uint8_t rank = 0;  // order within a pass, higher on top
};

struct MapPalette {
  std::uint32_t land;
};

const FeatureStyle& feature_style(MapFeature f, bool dark);
const MapPalette& map_palette(bool dark);

// Line width in pixels for a feature at a scale.
float feature_width_px(const FeatureStyle& s, double px_per_m);

inline std::uint16_t rgb565(std::uint32_t rgb) {
  return static_cast<std::uint16_t>(((rgb >> 8) & 0xF800) | ((rgb >> 5) & 0x07E0) |
                                    ((rgb >> 3) & 0x001F));
}

}  // namespace hog
