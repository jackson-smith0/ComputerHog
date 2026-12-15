# Street Maps Plan

**Goal:** real streets under the route on the map page, from OpenStreetMap vector maps on the
unit's eMMC, plus street names in turn prompts. Mockups: project files `street-maps/`.

**Map files:** Mapsforge binary maps (`.map`), the format Geoid itself uses (c606-oss
`docs/HARDWARE.md`). Free official ones come from download.mapsforge.org (Massachusetts is
192 MB). OpenStreetMap data is ODbL: the map page shows "© OpenStreetMap contributors".

**Decided (Jackson, 2026-12-15):** reuse only the c606-oss file reader (`main/mapfile.c`), keeping
its source header and listing changes as for the board files. Drawing, styling and screens
are ComputerHog's own code.

## Parts

1. **Map drawing core** (`core/map`, this PR). `MapFeature` from OSM tags, a style table for
   both themes, `MapCamera` (same projection as `map_geometry()`, north or heading up), a
   `MapSource` interface with an in-memory source, a small RGB565 rasteriser (filled rings
   with holes, thick and dashed lines, clipping) and `MapRenderer`, which collects the visible
   ways and draws them back to front without allocating once warmed up. Host tests on a
   made-up town; `map_preview_{dark,light}.bmp` in the build directory show the result.
2. **File reader.** Port `mapfile.c` behind `MapSource`, test it on a small `.map` fixture
   cut from OSM. FAT fast seek and aligned reads on the device (`CONFIG_FATFS_USE_FASTSEEK`).
3. **Map page.** Render into a canvas under the existing route line in the simulator and on
   the device (render task, PSRAM buffers, redraw after ~12 px of movement or a heading
   change), zoom buttons, scale bar, OSM credit. README screenshots updated.
4. **Navigation.** Street names from the map in the turn banner, turn zoom, off course on the
   map, level street labels.
5. **Getting maps on.** USB drive mode first; Settings > Maps downloading a region over Wi-Fi
   (the download layer comes from the Wi-Fi work: streamed to a temp file, resumable, renamed
   when complete).
6. Quick panel map options, light theme tuning, free ride trail.
