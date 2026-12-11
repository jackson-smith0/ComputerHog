#pragma once

#include <optional>

#include "hal/input.hpp"

namespace hog {

struct KeyEdge {
  Key key;
  bool down;
};

// Watches SDL keyboard events (without taking them from LVGL's SDL driver) and maps
// 1 = Power, 2 = Lap, 3 = Start. Escape or closing the window sets quit_requested().
void sdl_input_install();
std::optional<KeyEdge> sdl_input_next();
bool sdl_input_quit_requested();

}  // namespace hog
