// hog_catalog: writes tools/page_editor/catalog.js, everything the page editor needs to draw a
// preview that matches the device: cell boxes, numeral sizes and baselines, labels, units,
// colours and sample values from the built-in test ride at 900 s.
// Usage: hog_catalog <out.js>
#include <cJSON.h>
#include <lvgl.h>

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#include "core/io/gpx.hpp"
#include "core/replay/replay.hpp"
#include "core/ride/fields.hpp"
#include "core/ride/ride_engine.hpp"
#include "ui/field_view.hpp"
#include "ui/fonts/fonts.hpp"
#include "ui/layout.hpp"
#include "ui/pages_file.hpp"
#include "ui/route_pages.hpp"
#include "ui/status_bar.hpp"
#include "ui/theme.hpp"

namespace {

constexpr int kScreenW = 240;
constexpr int kScreenH = 320;
constexpr int kGap = 2;
constexpr int kSampleSecond = 900;

std::string hex(lv_color_t c) {
  char buf[8];
  std::snprintf(buf, sizeof buf, "#%02X%02X%02X", c.red, c.green, c.blue);
  return buf;
}

hog::RideSnapshot sample_snapshot() {
  std::ifstream in(HOG_SAMPLE_RIDE, std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  hog::RideEngine engine{hog::UserProfile{}};
  hog::Replay replay{hog::parse_gpx_track(ss.str())};
  engine.start(0);
  for (int s = 0; s <= kSampleSecond; ++s) {
    replay.advance_to(static_cast<hog::Millis>(s) * 1000, engine);
    engine.tick(static_cast<hog::Millis>(s) * 1000);
  }
  hog::RideSnapshot s = engine.snapshot();
  // Route fields as if following the route the editor's route page samples show: 82.4 km with
  // 1240 m of climbing, the next right turn 160 m away and 96 m left on the first climb.
  s.nav_active = true;
  s.turn_distance_m = 160;
  s.next_cue = hog::CueKind::kRight;
  s.route_remaining_m = 51100;
  s.route_ascent_remaining_m = 760;
  if (s.utc_s) s.eta_utc_s = *s.utc_s + 7020;
  s.climb_remaining_m = 1800;
  s.climb_ascent_left_m = 96;
  return s;
}

cJSON* palette_json(hog::ThemeMode m) {
  const hog::Palette& p = hog::palette(m);
  cJSON* o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "bg", hex(p.bg).c_str());
  cJSON_AddStringToObject(o, "surface", hex(p.surface).c_str());
  cJSON_AddStringToObject(o, "text", hex(p.text).c_str());
  cJSON_AddStringToObject(o, "text_muted", hex(p.text_muted).c_str());
  cJSON_AddStringToObject(o, "divider", hex(p.divider).c_str());
  cJSON_AddStringToObject(o, "accent", hex(p.accent).c_str());
  return o;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: hog_catalog <out.js>\n");
    return 2;
  }
  lv_init();
  const hog::RideSnapshot snap = sample_snapshot();
  std::vector<hog::FormattedField> samples;
  for (int i = 0; i < hog::kFieldCount; ++i) {
    samples.push_back(hog::format_field(static_cast<hog::FieldId>(i), snap, hog::Units::kMetric));
  }

  cJSON* root = cJSON_CreateObject();
  cJSON* screen = cJSON_AddObjectToObject(root, "screen");
  cJSON_AddNumberToObject(screen, "w", kScreenW);
  cJSON_AddNumberToObject(screen, "h", kScreenH);
  cJSON_AddNumberToObject(screen, "status_h", hog::kStatusBarH);
  cJSON_AddNumberToObject(screen, "gap", kGap);
  // Route pages: the view above the two fields.
  cJSON_AddNumberToObject(screen, "route_view_h",
                          hog::route_view_height(kScreenH - hog::kStatusBarH, kGap));
  // Text placement, as baselines: field labels and units sit 3 px from the cell top
  // (hog_text_12); the clock is centred in the status bar (hog_text_14).
  const auto baseline_below = [](int top, const lv_font_t& f) { return top + f.line_height - f.base_line; };
  cJSON* text = cJSON_AddObjectToObject(root, "text");
  cJSON_AddNumberToObject(text, "label_x", 8);
  cJSON_AddNumberToObject(text, "unit_right", 6);
  cJSON_AddNumberToObject(text, "label_size", 12);
  cJSON_AddNumberToObject(text, "label_baseline", baseline_below(3, hog_text_12));
  cJSON_AddNumberToObject(text, "clock_x", 8);
  cJSON_AddNumberToObject(text, "clock_size", 14);
  cJSON_AddNumberToObject(text, "clock_baseline",
                          baseline_below((hog::kStatusBarH - hog_text_14.line_height) / 2, hog_text_14));
  cJSON_AddNumberToObject(screen, "map_strip_h", hog::kMapStripH);
  cJSON* bands = cJSON_AddArrayToObject(root, "grade_bands");
  for (int b = 0; b < 4; ++b) cJSON_AddItemToArray(bands, cJSON_CreateString(hex(hog::grade_band_color(b)).c_str()));
  cJSON_AddNumberToObject(root, "max_pages", hog::kMaxPages);
  cJSON_AddNumberToObject(root, "max_name_chars", static_cast<double>(hog::kMaxPageNameChars));

  cJSON* themes = cJSON_AddObjectToObject(root, "themes");
  cJSON_AddItemToObject(themes, "light", palette_json(hog::ThemeMode::kLight));
  cJSON_AddItemToObject(themes, "dark", palette_json(hog::ThemeMode::kDark));

  cJSON* fields = cJSON_AddArrayToObject(root, "fields");
  for (int i = 0; i < hog::kFieldCount; ++i) {
    const auto id = static_cast<hog::FieldId>(i);
    const hog::FormattedField& f = samples[static_cast<std::size_t>(i)];
    cJSON* o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "key", std::string(hog::field_key(id)).c_str());
    cJSON_AddStringToObject(o, "name", std::string(hog::field_name(id)).c_str());
    cJSON_AddStringToObject(o, "group", std::string(hog::field_group(id)).c_str());
    cJSON_AddStringToObject(o, "label", f.label.c_str());
    cJSON_AddStringToObject(o, "unit", f.unit.c_str());
    cJSON_AddStringToObject(o, "sample", f.value.c_str());
    if (f.zone_kind != hog::ZoneKind::kNone && f.zone) {
      cJSON_AddStringToObject(o, "zone_color", hex(hog::zone_color(f.zone_kind, *f.zone)).c_str());
    }
    cJSON_AddItemToArray(fields, o);
  }

  // For every template cell and every field: [numeral px, baseline y within the cell].
  cJSON* templates = cJSON_AddArrayToObject(root, "templates");
  for (const hog::LayoutTemplate& t : hog::layout_templates()) {
    cJSON* o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "key", std::string(t.key).c_str());
    cJSON_AddStringToObject(o, "name", std::string(t.name).c_str());
    cJSON_AddNumberToObject(o, "slots", t.slot_count());
    cJSON_AddStringToObject(o, "kind", std::string(hog::page_kind_key(t.kind)).c_str());
    const std::vector<hog::FieldId> filler(static_cast<std::size_t>(t.slot_count()),
                                           hog::FieldId::kSpeed);
    const auto page = hog::make_page("X", t.key, filler);
    cJSON* cells = cJSON_AddArrayToObject(o, "cells");
    for (hog::CellRect rect : hog::compute_cells(*page, kScreenW, kScreenH - hog::kStatusBarH, kGap)) {
      cJSON* c = cJSON_CreateObject();
      cJSON_AddNumberToObject(c, "x", rect.x);
      cJSON_AddNumberToObject(c, "y", rect.y);
      cJSON_AddNumberToObject(c, "w", rect.w);
      cJSON_AddNumberToObject(c, "h", rect.h);
      cJSON* numerals = cJSON_AddArrayToObject(c, "numeral");
      for (int i = 0; i < hog::kFieldCount; ++i) {
        rect.field = static_cast<hog::FieldId>(i);
        const hog::NumeralSize size = hog::fit_numeral_size(rect, samples[static_cast<std::size_t>(i)].value);
        cJSON* pair = cJSON_CreateArray();
        cJSON_AddItemToArray(pair, cJSON_CreateNumber(hog::numeral_px(size)));
        cJSON_AddItemToArray(pair, cJSON_CreateNumber(hog::value_baseline(rect.h, size)));
        cJSON_AddItemToArray(numerals, pair);
      }
      cJSON_AddItemToArray(cells, c);
    }
    cJSON_AddItemToArray(templates, o);
  }

  cJSON* defaults = cJSON_Parse(hog::write_pages_json(hog::default_page_configs()).c_str());
  cJSON_AddItemToObject(root, "defaults", cJSON_DetachItemFromObject(defaults, "pages"));
  cJSON_Delete(defaults);

  char* json = cJSON_PrintUnformatted(root);
  std::ofstream out(argv[1], std::ios::binary);
  out << "// Generated by hog_catalog (tools/catalog). Do not edit: run tools/update_editor_catalog.sh.\n"
      << "window.HOG_CATALOG = " << json << ";\n";
  cJSON_free(json);
  cJSON_Delete(root);
  return out ? 0 : 1;
}
