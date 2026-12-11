#!/usr/bin/env bash
# Regenerates tools/page_editor/catalog.js from the C++ layouts, fields and theme.
# Run after changing layouts, fields, fonts or colours, then commit the file.
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
build="${1:-$root/build}"
cmake --build "$build" --target hog_catalog
"$build/tools/catalog/hog_catalog" "$root/tools/page_editor/catalog.js"
echo "tools/page_editor/catalog.js updated; commit it"
if command -v node >/dev/null && node -e "require('playwright')" 2>/dev/null; then
  node "$root/tools/page_editor/screenshot.cjs" "$root/docs/page-editor.png"
  echo "docs/page-editor.png updated; look at it and commit it"
else
  echo "Playwright not found: docs/page-editor.png not refreshed" >&2
fi
