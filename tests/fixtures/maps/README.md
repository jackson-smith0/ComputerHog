# Map test files

- `mapsforge_*.map` and the matching `mapsforge_*.xml` (the OSM input they were written from)
  are the reader test files of [mapsforge](https://github.com/mapsforge/mapsforge),
  `mapsforge-map-reader/src/test/resources/<name>/`, licensed LGPL-3.0.
- `town.map` is the map test town of `tests/map_fixtures.cpp`, written by
  `tools/map/make_test_maps.sh`, as is `crossing.map` (one street across two tiles, written
  without way clipping).
