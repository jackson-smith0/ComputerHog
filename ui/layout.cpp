#include "ui/layout.hpp"

#include <cmath>
#include <cstddef>
#include <numeric>

namespace hog {

std::vector<PageLayout> default_pages() {
  using F = FieldId;
  return {
      {"RIDE",
       {{F::kSpeed}, {F::kPower3s, F::kHeartRate}, {F::kDistance, F::kMovingTime},
        {F::kAvgSpeed, F::kAscent}},
       {2, 1, 1, 1}},
      {"POWER",
       {{F::kPower3s}, {F::kAvgPower, F::kNormalizedPower}, {F::kCadence, F::kKilojoules},
        {F::kIntensityFactor, F::kTss}},
       {2, 1, 1, 1}},
      {"CLIMB", {{F::kGrade}, {F::kAltitude, F::kAscent}, {F::kSpeed, F::kHeartRate}}, {2, 1, 1}},
      {"TIME", {{F::kMovingTime}, {F::kElapsedTime}, {F::kTimeOfDay, F::kDistance}}, {1, 1, 1}},
  };
}

std::vector<CellRect> compute_cells(const PageLayout& page, int width, int height, int gap) {
  std::vector<CellRect> out;
  const int n_rows = static_cast<int>(page.rows.size());
  if (n_rows == 0) return out;
  const int total_w = std::accumulate(page.row_weights.begin(), page.row_weights.end(), 0);
  const int avail = height - gap * (n_rows - 1);
  int y = 0;
  for (int r = 0; r < n_rows; ++r) {
    const int h = r == n_rows - 1 ? height - y : avail * page.row_weights[r] / total_w;
    const auto& row = page.rows[r];
    const int n = static_cast<int>(row.size());
    const int cw = (width - gap * (n - 1)) / n;
    int x = 0;
    for (int c = 0; c < n; ++c) {
      const int w = c == n - 1 ? width - x : cw;
      out.push_back({x, y, w, h, row[c]});
      x += w + gap;
    }
    y += h + gap;
  }
  return out;
}

int numeral_px(NumeralSize s) {
  switch (s) {
    case NumeralSize::k24: return 24;
    case NumeralSize::k32: return 32;
    case NumeralSize::k44: return 44;
    case NumeralSize::k56: return 56;
    case NumeralSize::k72: return 72;
    case NumeralSize::k96: return 96;
  }
  return 24;
}

int digit_advance(int px) { return static_cast<int>(std::lround(0.507 * px)); }
int digit_height(int px) { return static_cast<int>(std::lround(0.72 * px)); }

NumeralSize choose_numeral_size(int cell_w, int cell_h, int max_chars) {
  constexpr NumeralSize kLargestFirst[] = {NumeralSize::k96, NumeralSize::k72, NumeralSize::k56,
                                           NumeralSize::k44, NumeralSize::k32, NumeralSize::k24};
  for (NumeralSize s : kLargestFirst) {
    const int px = numeral_px(s);
    if (max_chars * digit_advance(px) <= cell_w - 12 && digit_height(px) + 22 <= cell_h) return s;
  }
  return NumeralSize::k24;
}

}  // namespace hog
