#pragma once

#include <cstdint>
#include <span>
#include <string_view>

// What a map way is, reduced from its OpenStreetMap tags to the few kinds the map draws.
namespace hog {

enum class MapFeature : std::uint8_t {
  kNone,  // not drawn
  // roads, major first
  kMotorway,
  kPrimary,
  kSecondary,
  kTertiary,
  kResidential,
  kService,
  kCycleway,
  kPath,
  kFootway,
  kTrack,
  // water lines
  kRiver,
  kStream,
  // areas (filled when the way is closed)
  kSea,   // natural=sea: sea polygons of official Mapsforge maps, drawn first
  kLand,  // natural=nosea: land on top of the sea
  kWater,
  kPark,
  kWood,
  kCount
};

// Tags are "key=value" strings, as map files store them. A highway tag wins over area tags,
// so a pedestrian square tagged highway=pedestrian + area=yes stays a road. A path that is
// signed for bikes (bicycle=designated) counts as a cycleway.
MapFeature classify(std::span<const std::string_view> tags);

bool is_area(MapFeature f);
bool is_road(MapFeature f);

}  // namespace hog
