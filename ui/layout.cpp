#include "ui/layout.hpp"

#include <cmath>
#include <cstddef>
#include <numeric>
#include <utility>

namespace hog {

int LayoutTemplate::slot_count() const {
  return std::accumulate(row_slots.begin(), row_slots.end(), 0);
}

const std::vector<LayoutTemplate>& layout_templates() {
  static const std::vector<LayoutTemplate> kTemplates = {
      {"full", "1 field", {1}, {1}},
      {"two_rows", "2 fields", {1, 1}, {1, 1}},
      {"three_rows", "3 fields in rows", {1, 1, 1}, {1, 1, 1}},
      {"hero_2", "Big field and 2", {1, 2}, {3, 2}},
      {"two_rows_2", "2 rows and 2", {1, 1, 2}, {1, 1, 1}},
      {"grid_4", "4 fields grid", {2, 2}, {1, 1}},
      {"hero_4", "Big field and 4", {1, 2, 2}, {2, 1, 1}},
      {"grid_6", "6 fields grid", {2, 2, 2}, {1, 1, 1}},
      {"hero_6", "Big field and 6", {1, 2, 2, 2}, {2, 1, 1, 1}},
      {"grid_8", "8 fields grid", {2, 2, 2, 2}, {1, 1, 1, 1}},
      {"map_2", "Route map and 2", {2}, {1}, PageKind::kMap},
      {"elevation_2", "Elevation and 2", {2}, {1}, PageKind::kElevation},
      {"climb_2", "Climb and 2", {2}, {1}, PageKind::kClimb},
  };
  return kTemplates;
}

std::string_view page_kind_key(PageKind k) {
  switch (k) {
    case PageKind::kData: return "data";
    case PageKind::kMap: return "map";
    case PageKind::kElevation: return "elevation";
    case PageKind::kClimb: return "climb";
  }
  return "data";
}

std::optional<PageKind> page_kind_from_key(std::string_view key) {
  for (PageKind k : {PageKind::kData, PageKind::kMap, PageKind::kElevation, PageKind::kClimb}) {
    if (page_kind_key(k) == key) return k;
  }
  return std::nullopt;
}

int route_view_height(int page_h, int gap) { return page_h - kRouteFieldsH - gap; }

const LayoutTemplate* find_template(std::string_view key) {
  for (const LayoutTemplate& t : layout_templates()) {
    if (t.key == key) return &t;
  }
  return nullptr;
}

std::optional<PageLayout> make_page(std::string name, std::string_view layout_key,
                                    const std::vector<FieldId>& fields) {
  const LayoutTemplate* t = find_template(layout_key);
  if (t == nullptr || static_cast<int>(fields.size()) != t->slot_count()) return std::nullopt;
  PageLayout page;
  page.name = std::move(name);
  page.layout_key = std::string(layout_key);
  page.kind = t->kind;
  page.row_weights = t->row_weights;
  std::size_t next = 0;
  for (int n : t->row_slots) {
    page.rows.emplace_back(fields.begin() + static_cast<std::ptrdiff_t>(next),
                           fields.begin() + static_cast<std::ptrdiff_t>(next + n));
    next += static_cast<std::size_t>(n);
  }
  return page;
}

std::vector<PageLayout> default_pages() {
  using F = FieldId;
  return {
      *make_page("RIDE", "hero_6",
                 {F::kSpeed, F::kPower3s, F::kHeartRate, F::kDistance, F::kMovingTime,
                  F::kAvgSpeed, F::kAscent}),
      *make_page("POWER", "hero_6",
                 {F::kPower3s, F::kAvgPower, F::kNormalizedPower, F::kCadence, F::kKilojoules,
                  F::kIntensityFactor, F::kTss}),
      *make_page("CLIMB", "hero_4", {F::kGrade, F::kAltitude, F::kAscent, F::kSpeed, F::kHeartRate}),
      *make_page("TIME", "two_rows_2",
                 {F::kMovingTime, F::kElapsedTime, F::kTimeOfDay, F::kDistance}),
  };
}

PageLayout default_map_page() {
  return *make_page("MAP", "map_2", {FieldId::kSpeed, FieldId::kDistRemaining});
}

std::vector<CellRect> compute_cells(const PageLayout& page, int width, int height, int gap) {
  std::vector<CellRect> out;
  const int n_rows = static_cast<int>(page.rows.size());
  if (n_rows == 0) return out;
  const int total_w = std::accumulate(page.row_weights.begin(), page.row_weights.end(), 0);
  // Route pages: the fields fill the strip at the bottom, under the route view.
  int y = 0;
  if (page.kind != PageKind::kData) {
    y = route_view_height(height, gap) + gap;
    height -= y;
  }
  const int y0 = y;
  const int avail = height - gap * (n_rows - 1);
  for (int r = 0; r < n_rows; ++r) {
    const int h = r == n_rows - 1 ? y0 + height - y : avail * page.row_weights[r] / total_w;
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

int value_baseline(int cell_h, NumeralSize s) {
  constexpr int kLabelRow = 22;
  constexpr int kBottomPad = 6;
  const int centred = kLabelRow + (cell_h - kBottomPad - kLabelRow + digit_height(numeral_px(s))) / 2;
  return centred < cell_h - kBottomPad ? centred : cell_h - kBottomPad;
}

}  // namespace hog
