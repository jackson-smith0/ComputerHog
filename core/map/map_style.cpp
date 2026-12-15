#include "core/map/map_style.hpp"

#include <algorithm>
#include <array>
#include <cstddef>

namespace hog {
namespace {

constexpr std::size_t kN = static_cast<std::size_t>(MapFeature::kCount);

// Tracks, paths and service roads clutter the overview: drawn only closer than 4 m a pixel.
constexpr float kDetail = 4;
// Residential streets and cycleways: up to 12 m a pixel (a few km across the screen).
constexpr float kStreets = 12;

constexpr FeatureStyle line(std::uint32_t c, std::uint32_t casing, float w, float lo, float hi,
                            float max_mpp, MapPass pass, std::uint8_t rank, bool dashed = false) {
  FeatureStyle s;
  s.color = c;
  s.casing = casing;
  s.width_m = w;
  s.min_px = lo;
  s.max_px = hi;
  s.max_m_per_px = max_mpp;
  s.dashed = dashed;
  s.pass = pass;
  s.rank = rank;
  return s;
}

constexpr FeatureStyle area(std::uint32_t c, std::uint8_t rank) {
  return line(c, 0, 0, 0, 0, 0, MapPass::kAreas, rank);
}

using Table = std::array<FeatureStyle, kN>;

constexpr Table dark_table() {
  Table t{};
  t[static_cast<std::size_t>(MapFeature::kMotorway)] =
      line(0x8A94A6, 0, 18, 3.0f, 14, 0, MapPass::kMajor, 4);
  t[static_cast<std::size_t>(MapFeature::kPrimary)] =
      line(0x7A8496, 0, 16, 2.8f, 13, 0, MapPass::kMajor, 3);
  t[static_cast<std::size_t>(MapFeature::kSecondary)] =
      line(0x6E7889, 0, 15, 2.6f, 13, 0, MapPass::kMajor, 2);
  t[static_cast<std::size_t>(MapFeature::kTertiary)] =
      line(0x5F6878, 0, 13, 2.2f, 11, 30, MapPass::kMajor, 1);
  t[static_cast<std::size_t>(MapFeature::kResidential)] =
      line(0x3B4350, 0, 9, 1.4f, 8, kStreets, MapPass::kMinor, 3);
  t[static_cast<std::size_t>(MapFeature::kService)] =
      line(0x313842, 0, 5, 1.0f, 5, kDetail, MapPass::kMinor, 2);
  t[static_cast<std::size_t>(MapFeature::kCycleway)] =
      line(0x34B26E, 0, 5, 1.6f, 4, kStreets, MapPass::kCycleways, 1, true);
  t[static_cast<std::size_t>(MapFeature::kPath)] =
      line(0x5C5648, 0, 3, 1.0f, 2.5f, kDetail, MapPass::kMinor, 1, true);
  t[static_cast<std::size_t>(MapFeature::kFootway)] =
      line(0x4A4F58, 0, 3, 1.0f, 2.5f, kDetail, MapPass::kMinor, 1, true);
  t[static_cast<std::size_t>(MapFeature::kTrack)] =
      line(0x6A5A40, 0, 3, 1.0f, 2.5f, kDetail, MapPass::kMinor, 1, true);
  t[static_cast<std::size_t>(MapFeature::kRiver)] =
      line(0x14324D, 0, 12, 1.5f, 8, 0, MapPass::kWaterways, 2);
  t[static_cast<std::size_t>(MapFeature::kStream)] =
      line(0x14324D, 0, 3, 1.0f, 2.5f, kDetail, MapPass::kWaterways, 1);
  t[static_cast<std::size_t>(MapFeature::kSea)] = area(0x14324D, 0);
  t[static_cast<std::size_t>(MapFeature::kLand)] = area(0x14181D, 1);
  t[static_cast<std::size_t>(MapFeature::kWood)] = area(0x132418, 2);
  t[static_cast<std::size_t>(MapFeature::kPark)] = area(0x15291D, 3);
  t[static_cast<std::size_t>(MapFeature::kWater)] = area(0x14324D, 4);
  return t;
}

constexpr Table light_table() {
  Table t{};
  t[static_cast<std::size_t>(MapFeature::kMotorway)] =
      line(0xFFE7C2, 0x9C8A6E, 18, 3.0f, 14, 0, MapPass::kMajor, 4);
  t[static_cast<std::size_t>(MapFeature::kPrimary)] =
      line(0xFFFFFF, 0x8E97A6, 16, 2.8f, 13, 0, MapPass::kMajor, 3);
  t[static_cast<std::size_t>(MapFeature::kSecondary)] =
      line(0xFFFFFF, 0x8E97A6, 15, 2.6f, 13, 0, MapPass::kMajor, 2);
  t[static_cast<std::size_t>(MapFeature::kTertiary)] =
      line(0xFFFFFF, 0xA3ABB8, 13, 2.2f, 11, 30, MapPass::kMajor, 1);
  t[static_cast<std::size_t>(MapFeature::kResidential)] =
      line(0xFFFFFF, 0xBAC2CE, 9, 1.4f, 8, kStreets, MapPass::kMinor, 3);
  t[static_cast<std::size_t>(MapFeature::kService)] =
      line(0xFFFFFF, 0xC9D0DA, 5, 1.0f, 5, kDetail, MapPass::kMinor, 2);
  t[static_cast<std::size_t>(MapFeature::kCycleway)] =
      line(0x1E8C4E, 0, 5, 1.6f, 4, kStreets, MapPass::kCycleways, 1, true);
  t[static_cast<std::size_t>(MapFeature::kPath)] =
      line(0x9C7E58, 0, 3, 1.0f, 2.5f, kDetail, MapPass::kMinor, 1, true);
  t[static_cast<std::size_t>(MapFeature::kFootway)] =
      line(0x9AA2AE, 0, 3, 1.0f, 2.5f, kDetail, MapPass::kMinor, 1, true);
  t[static_cast<std::size_t>(MapFeature::kTrack)] =
      line(0xA4844E, 0, 3, 1.0f, 2.5f, kDetail, MapPass::kMinor, 1, true);
  t[static_cast<std::size_t>(MapFeature::kRiver)] =
      line(0xA8D2EE, 0, 12, 1.5f, 8, 0, MapPass::kWaterways, 2);
  t[static_cast<std::size_t>(MapFeature::kStream)] =
      line(0xA8D2EE, 0, 3, 1.0f, 2.5f, kDetail, MapPass::kWaterways, 1);
  t[static_cast<std::size_t>(MapFeature::kSea)] = area(0xA8D2EE, 0);
  t[static_cast<std::size_t>(MapFeature::kLand)] = area(0xECEEF1, 1);
  t[static_cast<std::size_t>(MapFeature::kWood)] = area(0xBEDDBB, 2);
  t[static_cast<std::size_t>(MapFeature::kPark)] = area(0xCFE7CF, 3);
  t[static_cast<std::size_t>(MapFeature::kWater)] = area(0xA8D2EE, 4);
  return t;
}

constexpr Table kDark = dark_table();
constexpr Table kLight = light_table();
constexpr MapPalette kDarkPalette{0x14181D};
constexpr MapPalette kLightPalette{0xECEEF1};

}  // namespace

const FeatureStyle& feature_style(MapFeature f, bool dark) {
  const std::size_t i = static_cast<std::size_t>(f) < kN ? static_cast<std::size_t>(f) : 0;
  return dark ? kDark[i] : kLight[i];
}

const MapPalette& map_palette(bool dark) { return dark ? kDarkPalette : kLightPalette; }

float feature_width_px(const FeatureStyle& s, double px_per_m) {
  return std::clamp(static_cast<float>(s.width_m * px_per_m), s.min_px, s.max_px);
}

}  // namespace hog
