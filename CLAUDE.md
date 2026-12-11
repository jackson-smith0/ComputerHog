# ComputerHog notes for Claude

- Any change that affects how a screen looks must also update the README screenshots in the same
  commit: run `tools/update_screens.sh` and commit `docs/screens/`. The `readme_screens_current` test
  fails until they match the UI. Look at the regenerated images before committing. Regenerate them on
  x86-64 Linux (as CI): the check compares PNG bytes, which can differ on macOS or ARM.
- Any change to layouts, fields, fonts, colours or the page editor must also run
  `tools/update_editor_catalog.sh` and commit `tools/page_editor/catalog.js` and `docs/page-editor.png`.
  The `page_editor_catalog_current` test fails while the catalogue is stale.
- Build and test: `cmake -S . -B build -G Ninja && cmake --build build && ctest --test-dir build --output-on-failure`.
- Code builds with `-Werror -fno-exceptions -fno-rtti`; LVGL 9.6 deprecated APIs are errors too.
