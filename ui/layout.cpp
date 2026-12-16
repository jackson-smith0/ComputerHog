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
      {"map_2", "Map and 2", {2}, {1}, PageKind::kMap},
      {"map_4", "Map and 4", {2, 2}, {1, 1}, PageKind::kMap},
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

int route_view_height(int page_h, int gap, int field_rows) {
  const int fields_h = field_rows <= 1 ? kRouteFieldsH : field_rows * kRouteFieldsRowH + (field_rows - 1) * gap;
  return page_h - fields_h - gap;
}

const LayoutTemplate* find_template(std::string_view key) {
  for (const LayoutTemplate& t : layout_templates()) {
    if (t.key == key) return &t;
  }
  return nullptr;
}

std::string_view zone_style_key(ZoneStyle s) {
  switch (s) {
    case ZoneStyle::kOff: return "off";
    case ZoneStyle::kBar: return "bar";
    case ZoneStyle::kNumber: return "number";
    case ZoneStyle::kFill: return "fill";
    case ZoneStyle::kGauge: return "gauge";
  }
  return "off";
}

std::optional<ZoneStyle> zone_style_from_key(std::string_view key) {
  for (ZoneStyle s : {ZoneStyle::kOff, ZoneStyle::kBar, ZoneStyle::kNumber, ZoneStyle::kFill,
                      ZoneStyle::kGauge}) {
    if (zone_style_key(s) == key) return s;
  }
  return std::nullopt;
}

bool zone_style_allowed(FieldId id, ZoneStyle s) {
  const ZoneKind kind = field_zone_kind(id);
  if (s == ZoneStyle::kOff) return true;
  if (kind == ZoneKind::kNone) return false;
  return s != ZoneStyle::kGauge || kind == ZoneKind::kHeartRate;
}

ZoneStyle default_zone_style(FieldId id) {
  switch (field_zone_kind(id)) {
    case ZoneKind::kHeartRate: return ZoneStyle::kGauge;
    case ZoneKind::kPower: return ZoneStyle::kBar;
    case ZoneKind::kNone: break;
  }
  return ZoneStyle::kOff;
}

std::optional<PageLayout> make_page(std::string name, std::string_view layout_key,
                                    const std::vector<FieldId>& fields,
                                    const std::vector<ZoneStyle>& styles) {
  const LayoutTemplate* t = find_template(layout_key);
  if (t == nullptr || static_cast<int>(fields.size()) != t->slot_count()) return std::nullopt;
  if (!styles.empty() && styles.size() != fields.size()) return std::nullopt;
  PageLayout page;
  page.name = std::move(name);
  page.layout_key = std::string(layout_key);
  page.kind = t->kind;
  page.row_weights = t->row_weights;
  for (std::size_t i = 0; i < fields.size(); ++i) {
    const ZoneStyle st = styles.empty() ? default_zone_style(fields[i]) : styles[i];
    page.styles.push_back(zone_style_allowed(fields[i], st) ? st : ZoneStyle::kOff);
  }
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
      *make_page("MAP", "map_2", {F::kSpeed, F::kDistance}),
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
    y = route_view_height(height, gap, n_rows) + gap;
    height -= y;
  }
  const int y0 = y;
  const int avail = height - gap * (n_rows - 1);
  std::size_t slot = 0;
  for (int r = 0; r < n_rows; ++r) {
    const int h = r == n_rows - 1 ? y0 + height - y : avail * page.row_weights[r] / total_w;
    const auto& row = page.rows[r];
    const int n = static_cast<int>(row.size());
    const int cw = (width - gap * (n - 1)) / n;
    int x = 0;
    for (int c = 0; c < n; ++c) {
      const int w = c == n - 1 ? width - x : cw;
      const ZoneStyle st = slot < page.styles.size() ? page.styles[slot] : default_zone_style(row[c]);
      out.push_back({x, y, w, h, row[c], st});
      ++slot;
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

GaugeGeometry gauge_geometry(int w, int h) {
  constexpr double kPi = 3.14159265358979323846;
  const bool big = h > 100;
  GaugeGeometry g{};
  g.stroke = big ? 7 : 4;
  g.span_deg = big ? 120.0f : 80.0f;
  const int top = big ? 20 : 5;
  const double half = g.span_deg * kPi / 360.0;
  const double arc_w = w - (big ? 36 : 60);
  const double r = (arc_w / 2 - g.stroke) / std::sin(half);
  g.radius = static_cast<float>(r);
  g.cx = static_cast<float>(w) / 2.0f;
  g.cy = static_cast<float>(top + g.stroke + r);
  g.arc_bottom = static_cast<int>(std::lround(top + r * (1 - std::cos(half)) + 2 * g.stroke));
  g.heart_px = big ? 44 : 20;
  const int avail_h = h - g.arc_bottom - 4;
  const int avail_w = w - 2 * (g.heart_px + 6);
  constexpr NumeralSize kLargestFirst[] = {NumeralSize::k96, NumeralSize::k72, NumeralSize::k56,
                                           NumeralSize::k44, NumeralSize::k32, NumeralSize::k24};
  g.size = NumeralSize::k24;
  for (NumeralSize s : kLargestFirst) {
    const int px = numeral_px(s);
    if (digit_height(px) <= avail_h && 3 * digit_advance(px) <= avail_w) {
      g.size = s;
      break;
    }
  }
  g.value_mid_y = g.arc_bottom + (h - g.arc_bottom - 4) / 2;
  return g;
}

}  // namespace hog
