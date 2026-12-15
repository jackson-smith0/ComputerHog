#!/usr/bin/env bash
# Regenerates the home screen's images in ui/images from the SVGs here:
#   sir_loin_badge.c  from badge.svg, Sir Loin's head from sir-loin.svg (CrankHog's mascot) with
#                     his cap in ComputerHog orange
#   bike_icon.c       from bike.svg, white, tinted by the app
#   heart_icon.c, power_icon.c, speed_cadence_icon.c
#                     from the SVGs of the same names, for the Sensors page, white, tinted by
#                     the app
# Needs Node with Playwright's Chromium and python3 with Pillow. The .c files are committed, so
# normal builds need none of this.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
root="$(cd "$here/../.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
node "$here/render.cjs" "$here/badge.svg" "$tmp/badge.png" 40
python3 "$here/png_to_lvgl.py" "$tmp/badge.png" sir_loin_badge_40 "$root/ui/images/sir_loin_badge.c" badge.svg
node "$here/render.cjs" "$here/bike.svg" "$tmp/bike.png" 28
python3 "$here/png_to_lvgl.py" "$tmp/bike.png" bike_icon_28 "$root/ui/images/bike_icon.c" bike.svg
for icon in heart power speed_cadence; do
  node "$here/render.cjs" "$here/$icon.svg" "$tmp/$icon.png" 28
  python3 "$here/png_to_lvgl.py" "$tmp/$icon.png" "${icon}_icon_28" "$root/ui/images/${icon}_icon.c" "$icon.svg"
done
echo "ui/images written"
