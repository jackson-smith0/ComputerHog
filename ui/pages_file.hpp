#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "core/ride/fields.hpp"
#include "ui/layout.hpp"

// pages.json: the rider's data pages, written by the page editor (tools/page_editor).
//
// { "version": 1,
//   "pages": [ { "name": "RIDE", "layout": "hero_6", "visible": true,
//                "fields": ["speed", "power_3s", ...],
//                "zone_styles": ["off", "bar", ...] },
//              { "name": "MAP", "kind": "map", "layout": "map_2",
//                "fields": ["speed", "turn_distance"] } ] }
// "kind" is "data" (the default), "map", "elevation" or "climb", and must match the layout.
// "zone_styles" is optional, one per field: "off", "bar", "number", "fill", "gauge" (heart rate
// only) or "auto" (the field's default). The device writes it; older files and the page editor
// may leave it out.
namespace hog {

inline constexpr int kMaxPages = 10;
inline constexpr std::size_t kMaxPageNameChars = 12;

struct PageConfig {
  std::string name;
  std::string layout_key;
  PageKind kind = PageKind::kData;
  bool visible = true;
  std::vector<FieldId> fields;  // template slots, row by row
  std::vector<ZoneStyle> styles;  // one per field
};

// The page the ride screen shows for `c`, remembering `index` as its config_index.
PageLayout to_layout(const PageConfig& c, int index);
// The visible pages of `configs`, or default_pages() when none is visible.
std::vector<PageLayout> visible_layouts(const std::vector<PageConfig>& configs);

struct PagesLoad {
  std::vector<PageConfig> configs;  // every valid page, hidden ones included
  std::vector<PageLayout> pages;    // what the ride screen shows
  std::vector<std::string> errors;  // one line per problem found
  bool used_defaults = false;       // nothing usable: pages holds default_pages()
};

// Never fails: pages that cannot be used are dropped with an error, and when no visible page
// is left the default pages are returned.
PagesLoad parse_pages_json(std::string_view json);
std::string write_pages_json(const std::vector<PageConfig>& pages);

PageConfig to_config(const PageLayout& page);
std::vector<PageConfig> default_page_configs();

}  // namespace hog
