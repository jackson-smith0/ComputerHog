#!/usr/bin/env bash
# Regenerates the LVGL fonts in ui/fonts/. Needs python3 with fonttools, Node (npx) and network.
# The generated .c files are committed, so normal builds need none of this.
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
root="$(cd "$here/../.." && pwd)"
cache="$here/.cache"
out="$root/ui/fonts"
base="https://raw.githubusercontent.com/google/fonts/main/ofl/barlowsemicondensed"
conv="npx -y lv_font_conv@1.5.3"

mkdir -p "$cache" "$out"
for f in BarlowSemiCondensed-SemiBold.ttf BarlowSemiCondensed-Medium.ttf OFL.txt; do
  [ -f "$cache/$f" ] || curl -fsSL "$base/$f" -o "$cache/$f"
done
cp "$cache/OFL.txt" "$out/OFL.txt"

python3 "$here/freeze_tnum.py" "$cache/BarlowSemiCondensed-SemiBold.ttf" "$cache/num.ttf"

# Digits, decimal point, colon, minus, en dash and space.
for px in 96 72 56 44 32 24; do
  $conv --bpp 4 --format lvgl --no-compress --size "$px" \
    --font "$cache/num.ttf" -r 0x20,0x2D,0x2E,0x30-0x3A,0x2013 \
    --lv-font-name "hog_num_$px" --lv-include lvgl.h -o "$out/hog_num_$px.c"
done

# ASCII plus copyright (map credit) and degree signs.
for px in 18 14 12; do
  $conv --bpp 4 --format lvgl --no-compress --size "$px" \
    --font "$cache/BarlowSemiCondensed-Medium.ttf" -r 0x20-0x7E,0xA9,0xB0 \
    --lv-font-name "hog_text_$px" --lv-include lvgl.h -o "$out/hog_text_$px.c"
done
# The startup screen's name only: the letters of "ComputerHog", SemiBold.
$conv --bpp 4 --format lvgl --no-compress --size 38 \
  --font "$cache/BarlowSemiCondensed-SemiBold.ttf" --symbols "ComputerHog" \
  --lv-font-name hog_title_38 --lv-include lvgl.h -o "$out/hog_title_38.c"

# Same fonts for the page editor preview.
python3 "$here/web_fonts.py" "$cache/num.ttf" "$cache/BarlowSemiCondensed-Medium.ttf" \
  "$root/tools/page_editor/fonts.css"

# Keep machine-specific paths out of the committed files.
sed -i "s|$root/||g" "$out"/*.c
echo "fonts written to $out"
