#pragma once

#include <lvgl.h>

#include "core/ride/fields.hpp"

namespace hog {

enum class ThemeMode { kLight, kDark };

struct Palette {
  lv_color_t bg, surface, text, text_muted, divider, accent, alert, paused;
};

const Palette& palette(ThemeMode mode);

// Zone colors, 0-based zone index. Power has 7 zones, heart rate 5.
lv_color_t zone_color(ZoneKind kind, int zone);

}  // namespace hog
