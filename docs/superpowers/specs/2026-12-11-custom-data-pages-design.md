# Customizable data pages: fixed layouts plus a browser page editor

## Context

The four data pages (RIDE, POWER, CLIMB, TIME) are hard-coded in `ui/layout.cpp:default_pages()`. The rider wants to choose, at home before a ride, how many fields each page has and what metric goes in each field. Decisions made in conversation:

- **Editing happens on a phone or computer, not on the device** (approach A): a browser editor with a live preview writes a small settings file that the device reads at startup. In Phase 6 the device serves this same page over home Wi-Fi.
- **Layouts come from a fixed set of about 10 tuned templates** (not free-form rows), so every page looks good and numbers stay large. The rider picks a template, then a metric for each slot.

Intended outcome: the rider builds pages in the editor, sees an accurate preview, saves `pages.json`, and the simulator (now) and device (later) show exactly those pages.

## Design

### Layout templates (`ui/layout.hpp/.cpp`, pure C++ in `hog_layout`)

`struct LayoutTemplate { std::string_view key, name; std::vector<int> row_slots; std::vector<int> row_weights; int slot_count() const; };` and `const std::vector<LayoutTemplate>& layout_templates();`

| key | fields | rows (slots per row) | weights |
|---|---|---|---|
| `full` | 1 | 1 | 1 |
| `two_rows` | 2 | 1,1 | 1,1 |
| `three_rows` | 3 | 1,1,1 | 1,1,1 |
| `hero_2` | 3 | 1,2 | 3,2 |
| `two_rows_2` | 4 | 1,1,2 | 1,1,1 (today's TIME) |
| `grid_4` | 4 | 2,2 | 1,1 |
| `hero_4` | 5 | 1,2,2 | 2,1,1 (today's CLIMB) |
| `grid_6` | 6 | 2,2,2 | 1,1,1 |
| `hero_6` | 7 | 1,2,2,2 | 2,1,1,1 (today's RIDE and POWER) |
| `grid_8` | 8 | 2,2,2,2 | 1,1,1,1 |

- `PageLayout` gains `std::string layout_key`; new `std::optional<PageLayout> make_page(name, layout_key, fields)` (nullopt when the key is unknown or the field count is wrong). `default_pages()` is rebuilt from templates and renders identically, so the README screenshots do not change.
- `compute_cells`, `choose_numeral_size`, `FieldView`'s measured step-down are reused unchanged.

### Field catalogue (`core/ride/fields.hpp/.cpp`)

Add stable string keys and editor names for all 27 `FieldId`s: `field_key(FieldId) -> std::string_view` (`"speed"`, `"power_3s"`, ...), `field_from_key(std::string_view) -> std::optional<FieldId>`, `field_name(FieldId)` ("Power, 3 s average"), `field_group(FieldId)` (Speed, Distance and time, Elevation, Heart rate, Power, Cadence, Device). Keys are the file format and never change once shipped.

### Settings file `pages.json` (`ui/pages_file.hpp/.cpp`, in `hog_layout`, uses cJSON)

```json
{ "version": 1,
  "pages": [ { "name": "RIDE", "layout": "hero_6", "visible": true,
               "fields": ["speed", "power_3s", "heart_rate", "distance", "moving_time", "avg_speed", "ascent"] } ] }
```

- `PagesLoad parse_pages_json(std::string_view)` returns the visible pages plus a list of error strings; `std::string write_pages_json(const std::vector<PageConfig>&)`.
- Rules: up to 10 pages, page names up to 12 characters. A page with an unknown layout, an unknown field key or the wrong number of fields is dropped with an error. Hidden pages are kept in the file but not shown. If nothing valid and visible remains, or the file is missing or not JSON, the default pages are used. The device never fails to show a ride screen.
- cJSON (MIT) is fetched with FetchContent for host builds; ESP-IDF ships the same library, so the parser is shared in Phase 4.

### Wiring

- `App(RideEngine&, ThemeMode, int utc_offset_min = 0, std::vector<PageLayout> pages = default_pages())` passes pages to `RideScreen` (which already takes them).
- `hog_sim --pages <file.json>` loads a file (errors printed, defaults on failure); headless screenshots name files by page name.

### Browser editor (`tools/page_editor/`)

- `index.html` + `editor.js` + `editor.css`, vanilla JS, no dependencies, works opened straight from disk (`file://`) and later served by the device. Must stay small enough to embed in firmware (target under 150 KB including fonts).
- Screen: page list on the left (add, duplicate, delete, reorder, rename, show/hide), a 2x preview of the selected page (light/dark toggle), a strip of layout thumbnails, and a field picker that opens when a cell is tapped, grouped by `field_group`. Changing to a layout with fewer slots keeps the first N fields; more slots fill with sensible defaults.
- **Load** opens an existing `pages.json`; **Save** downloads one. Starts from the default pages.
- **Preview fidelity:** a host tool `hog_catalog` writes `tools/page_editor/catalog.js` (`window.HOG_CATALOG = {...}`) from the C++ code: every template's cell rectangles at 240x300, the numeral pixel size chosen for every (template, cell, field), field keys, names, groups, labels and units, and sample values formatted from the synthetic ride at 900 s. `build_fonts.sh` also writes `fonts.css` with the Barlow subsets as base64 `@font-face`. The editor only draws what the catalogue says, so its geometry and font sizes match the device exactly.
- Test `page_editor_catalog_current` fails when the committed `catalog.js` differs from what `hog_catalog` produces (same pattern as `readme_screens_current`); `tools/update_editor_catalog.sh` refreshes it.

### Tests (doctest unless noted)

- Every template: slot count matches rows, cells tile 240x300 with no overlap, and every field in every cell gets numerals of at least 32 px (`choose_numeral_size >= k32`).
- `default_pages()` equals the old hard-coded pages (rows and weights).
- Field keys: all 27 unique, round-trip through `field_from_key`.
- `pages.json`: round-trip write then parse; unknown layout, unknown field, wrong count, too many pages, hidden pages, empty or invalid JSON each give the documented result and error text.
- UI smoke: `App` with a custom one-page `full` layout renders and `page_index` stays 0 on next page.
- Simulator: `hog_sim --pages tests/fixtures/pages_custom.json --headless` produces one PNG per visible page.
- Editor (Playwright script under `tools/page_editor/test/`, run in CI with the preinstalled Chromium): load editor, switch RIDE to `grid_4`, set a field, save; the saved file parses in C++ with no errors, and the preview's cell boxes match the catalogue.

### Docs

- README: "Customize your pages" section with an editor screenshot and the `--pages` usage. Screens section unchanged (defaults render the same).
- Design written to `docs/superpowers/specs/2026-12-11-custom-data-pages-design.md`, then an implementation plan via writing-plans, executed natively like Phases 0-1, on the same branch and PR.

## Not in scope

- On-device page editing, imperial preview in the editor, per-page themes, page names shown on the device, Wi-Fi serving of the editor (Phase 6), saving `pages.json` on the device (Phase 2 settings storage and Phase 4 storage).

## Verification

1. `cmake -S . -B build -G Ninja && cmake --build build && ctest --test-dir build --output-on-failure`: all tests including the new parser, template, catalogue and screenshot checks pass.
2. Open `tools/page_editor/index.html` in Chromium via Playwright, build a page (for example `grid_8`), save `pages.json`, run `hog_sim --pages pages.json --headless --at 900 --out /tmp/x`, and compare the PNG side by side with the editor preview screenshot.
3. Feed a broken `pages.json` (bad key, wrong count, garbage) to `hog_sim` and confirm it prints the errors and still shows the default pages.
4. Regenerate README screenshots with `tools/update_screens.sh` and confirm they are unchanged; send the user the editor screenshot and a custom-page render.
