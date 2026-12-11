#include "ui/fonts/fonts.hpp"

namespace hog {

const lv_font_t* numeral_font(NumeralSize s) {
  switch (s) {
    case NumeralSize::k24: return &hog_num_24;
    case NumeralSize::k32: return &hog_num_32;
    case NumeralSize::k44: return &hog_num_44;
    case NumeralSize::k56: return &hog_num_56;
    case NumeralSize::k72: return &hog_num_72;
    case NumeralSize::k96: return &hog_num_96;
  }
  return &hog_num_24;
}

}  // namespace hog
