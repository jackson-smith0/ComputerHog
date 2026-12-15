#include "core/map/map_feature.hpp"

#include <array>

namespace hog {
namespace {

struct Rule {
  std::string_view tag;
  MapFeature feature;
};

// Exact "key=value" matches. Order inside a group does not matter: a way has one value per key.
constexpr std::array kHighway = {
    Rule{"highway=motorway", MapFeature::kMotorway},
    Rule{"highway=motorway_link", MapFeature::kMotorway},
    Rule{"highway=trunk", MapFeature::kMotorway},
    Rule{"highway=trunk_link", MapFeature::kMotorway},
    Rule{"highway=primary", MapFeature::kPrimary},
    Rule{"highway=primary_link", MapFeature::kPrimary},
    Rule{"highway=secondary", MapFeature::kSecondary},
    Rule{"highway=secondary_link", MapFeature::kSecondary},
    Rule{"highway=tertiary", MapFeature::kTertiary},
    Rule{"highway=tertiary_link", MapFeature::kTertiary},
    Rule{"highway=residential", MapFeature::kResidential},
    Rule{"highway=unclassified", MapFeature::kResidential},
    Rule{"highway=living_street", MapFeature::kResidential},
    Rule{"highway=road", MapFeature::kResidential},
    Rule{"highway=service", MapFeature::kService},
    Rule{"highway=cycleway", MapFeature::kCycleway},
    Rule{"highway=path", MapFeature::kPath},
    Rule{"highway=bridleway", MapFeature::kPath},
    Rule{"highway=footway", MapFeature::kFootway},
    Rule{"highway=pedestrian", MapFeature::kFootway},
    Rule{"highway=steps", MapFeature::kFootway},
    Rule{"highway=track", MapFeature::kTrack},
};

constexpr std::array kOther = {
    Rule{"waterway=river", MapFeature::kRiver},
    Rule{"waterway=canal", MapFeature::kRiver},
    Rule{"natural=coastline", MapFeature::kRiver},
    Rule{"waterway=stream", MapFeature::kStream},
    Rule{"waterway=drain", MapFeature::kStream},
    Rule{"waterway=ditch", MapFeature::kStream},
    Rule{"natural=sea", MapFeature::kSea},
    Rule{"natural=nosea", MapFeature::kLand},
    Rule{"natural=water", MapFeature::kWater},
    Rule{"waterway=riverbank", MapFeature::kWater},
    Rule{"landuse=reservoir", MapFeature::kWater},
    Rule{"landuse=basin", MapFeature::kWater},
    Rule{"leisure=park", MapFeature::kPark},
    Rule{"leisure=garden", MapFeature::kPark},
    Rule{"leisure=playground", MapFeature::kPark},
    Rule{"leisure=pitch", MapFeature::kPark},
    Rule{"leisure=golf_course", MapFeature::kPark},
    Rule{"landuse=grass", MapFeature::kPark},
    Rule{"landuse=meadow", MapFeature::kPark},
    Rule{"landuse=recreation_ground", MapFeature::kPark},
    Rule{"landuse=village_green", MapFeature::kPark},
    Rule{"landuse=cemetery", MapFeature::kPark},
    Rule{"natural=grassland", MapFeature::kPark},
    Rule{"natural=heath", MapFeature::kPark},
    Rule{"natural=scrub", MapFeature::kWood},
    Rule{"natural=wood", MapFeature::kWood},
    Rule{"landuse=forest", MapFeature::kWood},
};

template <std::size_t N>
MapFeature match(const std::array<Rule, N>& rules, std::string_view tag) {
  for (const Rule& r : rules) {
    if (r.tag == tag) return r.feature;
  }
  return MapFeature::kNone;
}

}  // namespace

MapFeature classify(std::span<const std::string_view> tags) {
  MapFeature highway = MapFeature::kNone;
  MapFeature other = MapFeature::kNone;
  bool bike_designated = false;
  for (std::string_view t : tags) {
    if (t == "bicycle=designated") bike_designated = true;
    if (highway == MapFeature::kNone) highway = match(kHighway, t);
    if (other == MapFeature::kNone) other = match(kOther, t);
  }
  if (highway == MapFeature::kPath && bike_designated) return MapFeature::kCycleway;
  if (highway == MapFeature::kFootway && bike_designated) return MapFeature::kCycleway;
  return highway != MapFeature::kNone ? highway : other;
}

bool is_area(MapFeature f) { return f >= MapFeature::kSea && f <= MapFeature::kWood; }

bool is_road(MapFeature f) { return f >= MapFeature::kMotorway && f <= MapFeature::kTrack; }

}  // namespace hog
