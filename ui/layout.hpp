#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/ride/fields.hpp"

// Pure layout math for data pages. No LVGL here, so host tests link it directly.
namespace hog {

// What a page shows above its fields: only fields, or a route view with two fields below it.
enum class PageKind { kData, kMap, kElevation, kClimb };

std::string_view page_kind_key(PageKind k);  // "data", "map", "elevation", "climb"
std::optional<PageKind> page_kind_from_key(std::string_view key);

// How a field with zones (heart rate, power) shows its zone colour: not at all, a bar on the
// left edge, the number in the colour, the whole field filled with it, or (heart rate only) an
// arc of the five zones with a marker above the number and a heart in the colour.
enum class ZoneStyle { kOff, kBar, kNumber, kFill, kGauge };

std::string_view zone_style_key(ZoneStyle s);  // "off", "bar", "number", "fill", "gauge"
std::optional<ZoneStyle> zone_style_from_key(std::string_view key);
// The styles `id` can use: none for a field without zones, kGauge for heart rate only.
bool zone_style_allowed(FieldId id, ZoneStyle s);
// What a field shows when the rider has not chosen: the gauge for heart rate, the bar for the
// power fields, kOff for the rest.
ZoneStyle default_zone_style(FieldId id);

struct PageLayout {
  std::string name;
  PageKind kind = PageKind::kData;
  std::string layout_key;  // a LayoutTemplate key
  std::vector<std::vector<FieldId>> rows;
  std::vector<int> row_weights;  // same length as rows
  // One per slot, row by row (as the fields of the rows run). Empty: every field's default.
  std::vector<ZoneStyle> styles;
  // The page in the rider's page list (PageConfig) this was made from, or -1.
  int config_index = -1;
};

// The fixed set of page layouts a rider can choose from. Each is tuned so every field keeps
// numerals of 32 px or more.
struct LayoutTemplate {
  std::string_view key;
  std::string_view name;
  std::vector<int> row_slots;    // fields per row
  std::vector<int> row_weights;  // relative row heights
  PageKind kind = PageKind::kData;
  int slot_count() const;
};

const std::vector<LayoutTemplate>& layout_templates();
const LayoutTemplate* find_template(std::string_view key);

// Fills a template's slots, row by row, with `fields`. Empty when the key is unknown or the
// number of fields does not match the template.
std::optional<PageLayout> make_page(std::string name, std::string_view layout_key,
                                    const std::vector<FieldId>& fields,
                                    const std::vector<ZoneStyle>& styles = {});

std::vector<PageLayout> default_pages();
// The MAP page shown first when a route is loaded and the rider has no map page.
PageLayout default_map_page();

struct CellRect {
  int x, y, w, h;
  FieldId field;
  ZoneStyle style = ZoneStyle::kOff;
};

// Route pages keep their fields in a strip at the bottom of the page: one row this tall, or two
// rows of kRouteFieldsRowH (the map with four fields).
inline constexpr int kRouteFieldsH = 80;
inline constexpr int kRouteFieldsRowH = 66;
// Height of the route view above that strip, for `field_rows` rows of fields.
int route_view_height(int page_h, int gap, int field_rows = 1);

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

// y of the value's baseline inside a cell: digits centred below the 22 px label row, but never
// lower than 6 px above the bottom edge.
int value_baseline(int cell_h, NumeralSize s);

// Where the heart rate gauge goes in a cell of w x h: an arc of five zones across the top, the
// number centred below it and a heart left of the number. Cells over 100 px tall get the big
// gauge (thicker, wider arc), smaller ones a flatter, thinner arc that fits under the label row.
struct GaugeGeometry {
  int stroke;       // arc thickness
  float span_deg;   // angle the arc covers, centred on straight up
  float radius;     // to the middle of the stroke
  float cx, cy;     // arc centre, in cell coordinates
  int arc_bottom;   // lowest y the arc reaches
  int heart_px;     // the heart image's size (20 or 44)
  NumeralSize size;  // the number's size
  int value_mid_y;   // y of the middle of the digits
};
GaugeGeometry gauge_geometry(int w, int h);

}  // namespace hog
