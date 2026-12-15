# Mapsforge map file reader (from c606-oss)

`mapfile.c` and `mapfile.h` come from [c606-oss](https://github.com/HighwayStar/c606-oss) by the
c606-oss authors, licensed GPL-3.0-or-later, taken from `main/` at commit
`ec9f1ee6ef88bda847091ef94180399831e63f87` (Nov 1, 2026). They read
[Mapsforge binary map files](https://github.com/mapsforge/mapsforge/blob/master/docs/Specification-Binary-Map-File.md)
(versions 3 to 5), the format Geoid's own maps use and that download.mapsforge.org serves.
c606-oss ran this reader on a Geoid CC700 Pro with an official Mapsforge v5 map.

Only the reader is reused (decided 2026-12-15). Drawing, styling and the map screens are
ComputerHog's own code in `core/map/` and `ui/`; `core/map/mapsforge_source.cpp` joins them.

| File | Changed |
|---|---|
| `mapfile.c` | debug files: the 32-byte way signature is read before the way's size (where the Mapsforge spec and Java reader have it), not skipped inside the way record. Found with the upstream `with_data` test file. Only debug files are affected; Geoid's and official maps have no debug info. |
| `mapfile.c` | corrupt files: a zoom interval whose zooms are out of order or above 25 is rejected at open (a max zoom of 255 looped forever in `mapfile_read_base_tile`, whose loop now uses an `int`), and a way block whose point count needs more bytes than the record has left is rejected (a flipped byte gave 137 million points). Found by fuzzing in the PR 18 review. |
| `mapfile.c`, `mapfile.h` | speed: `mapfile_t::subtile_mask` names the 4 x 4 sub-tiles of the base tile that are on screen, and ways the file marks as only in other sub-tiles are skipped right after their sub-tile bitmap, before anything else in them is decoded. A street view reads a few of the 16. `subtile_done` skips ways in sub-tiles already read, so a cached tile can be filled in piece by piece without reading a way twice. |
| `host/esp_err.h`, `host/esp_log.h` | ComputerHog's own: host stand-ins for the two ESP-IDF headers the reader includes |

The reader keeps one shared 8 KB read buffer for all open maps, so maps must be read from one
task at a time. On the device it needs `CONFIG_FATFS_USE_FASTSEEK` to seek quickly in large
files (c606-oss `docs/HARDWARE.md`).

To take a newer c606-oss version: copy the two files again, keep the header, update the commit
here and in each header, and run the `mapsforge:*` tests.

## Test maps

`tests/fixtures/maps/` holds `.map` files written by the real Mapsforge writer:

- `mapsforge_*.map` (+ `input.xml`) are the upstream reader test files from
  [mapsforge](https://github.com/mapsforge/mapsforge) `mapsforge-map-reader/src/test/resources/`
  (LGPL-3.0), checked against the expectations of its own Java tests.
- `town.map` is the test town of `tests/map_fixtures.cpp`, written by
  `tools/map/make_test_maps.sh` (osmosis 0.49.2 and mapsforge-map-writer 0.25.0 from Maven
  Central), so the file reader and the in-memory town can be compared.
