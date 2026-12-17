#pragma once

#include <lvgl.h>

#include "ui/layout.hpp"

extern "C" {
extern const lv_font_t hog_num_96;
extern const lv_font_t hog_num_72;
extern const lv_font_t hog_num_56;
extern const lv_font_t hog_num_44;
extern const lv_font_t hog_num_32;
extern const lv_font_t hog_num_24;
extern const lv_font_t hog_text_18;
extern const lv_font_t hog_text_14;
extern const lv_font_t hog_text_12;
// Only the letters of "ComputerHog", SemiBold, for the startup screen.
extern const lv_font_t hog_title_38;
}

namespace hog {

// Barlow Semi Condensed SemiBold with tabular digits, at the given size.
const lv_font_t* numeral_font(NumeralSize s);

}  // namespace hog
