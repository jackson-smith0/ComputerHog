#include "ui/theme.hpp"

#include <array>
#include <cstdint>

namespace hog {
namespace {

constexpr std::array<std::uint32_t, 7> kPowerZones = {0x8A94A6, 0x2D9CDB, 0x27AE60, 0xF2C94C,
                                                      0xF2994A, 0xEB5757, 0x9B51E0};
// HR zones 1-5 reuse power colors 1, 2, 3, 5 and 6.
constexpr std::array<int, 5> kHeartRateToPower = {0, 1, 2, 4, 5};

}  // namespace

const Palette& palette(ThemeMode mode) {
  static const Palette dark{lv_color_hex(0x0B0D10), lv_color_hex(0x161A20), lv_color_hex(0xF5F7FA),
                            lv_color_hex(0x8A94A6), lv_color_hex(0x262C35), lv_color_hex(0xFF6B1A),
                            lv_color_hex(0xE5484D), lv_color_hex(0xF5A524)};
  static const Palette light{lv_color_hex(0xFFFFFF), lv_color_hex(0xF1F3F6),
                             lv_color_hex(0x0B0D10), lv_color_hex(0x5B6577),
                             lv_color_hex(0xD9DEE5), lv_color_hex(0xFF6B1A),
                             lv_color_hex(0xE5484D), lv_color_hex(0xF5A524)};
  return mode == ThemeMode::kDark ? dark : light;
}

lv_color_t zone_color(ZoneKind kind, int zone) {
  if (zone < 0) zone = 0;
  switch (kind) {
    case ZoneKind::kPower:
      return lv_color_hex(kPowerZones[zone < 7 ? zone : 6]);
    case ZoneKind::kHeartRate:
      return lv_color_hex(kPowerZones[kHeartRateToPower[zone < 5 ? zone : 4]]);
    case ZoneKind::kNone:
      break;
  }
  return lv_color_hex(kPowerZones[0]);
}

}  // namespace hog
