#!/usr/bin/env bash
# Regenerates the README screenshots in docs/screens/ from the current UI.
# Run after any change that affects what the screens look like, then commit docs/screens/.
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
build="${1:-$root/build}"
cmake --build "$build" --target hog_sim
rm -f "$root"/docs/screens/*.png
"$build/platform/sim/hog_sim" --headless --at 900 --flow --scale 2 --out "$root/docs/screens" \
  --route "$root/tests/fixtures/nav_route.gpx" --nav-replay "$root/tests/fixtures/nav_ride.gpx" \
  --maps "$root/tests/fixtures/maps"
echo "docs/screens updated; commit them with the UI change"
