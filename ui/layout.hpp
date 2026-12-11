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

struct PageLayout {
  std::string name;
  PageKind kind = PageKind::kData;
  std::string layout_key;  // a LayoutTemplate key
  std::vector<std::vector<FieldId>> rows;
  std::vector<int> row_weights;  // same length as rows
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
                                    const std::vector<FieldId>& fields);

std::vector<PageLayout> default_pages();
// The MAP page shown first when a route is loaded and the rider has no map page.
PageLayout default_map_page();

struct CellRect {
  int x, y, w, h;
  FieldId field;
};

// Route pages keep their fields in a strip this tall at the bottom of the page.
inline constexpr int kRouteFieldsH = 80;
// Height of the route view above that strip.
int route_view_height(int page_h, int gap);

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

}  // namespace hog
