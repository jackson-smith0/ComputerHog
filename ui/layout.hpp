#pragma once

#include <string>
#include <vector>

#include "core/ride/fields.hpp"

// Pure layout math for data pages. No LVGL here, so host tests link it directly.
namespace hog {

struct PageLayout {
  std::string name;
  std::vector<std::vector<FieldId>> rows;
  std::vector<int> row_weights;  // same length as rows
};

std::vector<PageLayout> default_pages();

struct CellRect {
  int x, y, w, h;
  FieldId field;
};

// Rows split the height by weight (remainder pixels go to the last row); cells in a row
// split the width equally. `gap` px separate rows and cells.
std::vector<CellRect> compute_cells(const PageLayout& page, int width, int height, int gap);

enum class NumeralSize { k24, k32, k44, k56, k72, k96 };

int numeral_px(NumeralSize s);
// Barlow Semi Condensed SemiBold metrics: tabular advance 0.507 em, digit height 0.72 em.
int digit_advance(int px);
int digit_height(int px);

// Largest numeral size whose digits fit the cell: max_chars * advance <= w - 12 and
// digit height + 22 <= h (label row and bottom padding). Falls back to k24.
NumeralSize choose_numeral_size(int cell_w, int cell_h, int max_chars);

}  // namespace hog
