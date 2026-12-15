#!/bin/sh
# Writes the test maps in tests/fixtures/maps/ with the real Mapsforge writer: town.map, the map
# test town (tests/map_fixtures.cpp), crossing.map and nav_area.map. Uses
# osmosis and the Mapsforge map writer from Maven Central. Needs Java 11+, Python 3,
# curl and a configured build directory. Usage: tools/map/make_test_maps.sh [build-dir]
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd)
build=${1:-$root/build}
cache=$root/tools/map/.cache
mkdir -p "$cache"
m2=https://repo1.maven.org/maven2
fetch() {  # url sha256
  f=$cache/$(basename "$1")
  [ -f "$f" ] || curl -sSfL -o "$f" "$1"
  echo "$2  $f" | sha256sum -c --quiet -
}
fetch $m2/org/openstreetmap/osmosis/osmosis-core/0.49.2/osmosis-core-0.49.2.jar a7e559c4d5cdeea03731a6c645f74e8b47e60d8be6a83a07173c1abbf0bb480e
fetch $m2/org/openstreetmap/osmosis/osmosis-xml/0.49.2/osmosis-xml-0.49.2.jar de3e1586256d07abb19c0a015d2c850aa018adc78ed5b07b8adcdbad4bf42f96
fetch $m2/org/mapsforge/mapsforge-map-writer/0.25.0/mapsforge-map-writer-0.25.0-jar-with-dependencies.jar c132d97d492707b30f2bf0c594ce9009eac9a8bde4e6be8ad97a005a506f4b68
fetch $m2/net/sf/jpf/jpf/1.5/jpf-1.5.jar 1c9d501d76fd6a77073d1bfeb45d1be9c28f57e98081075587fa4a75ef095928
fetch $m2/commons-codec/commons-codec/1.16.0/commons-codec-1.16.0.jar 56595fb20b0b85bc91d0d503dad50bb7f1b9afc0eed5dffa6cbb25929000484d
fetch $m2/org/apache/commons/commons-compress/1.24.0/commons-compress-1.24.0.jar fbf2c5d275e513c08f4e4fb539726dbf3ac2142af956ba93efb983244f0c36bd
fetch $m2/commons-logging/commons-logging/1.1.1/commons-logging-1.1.1.jar ce6f913cad1f0db3aad70186d65c5bc7ffcc9a99e3fe8e0b137312819f7c362f
cp=$(ls "$cache"/*.jar | tr '\n' ':')

cmake --build "$build" --target town_osm
osm=$cache/town.osm
"$build/tests/town_osm" "$osm"
# Simplification nearly off, so the file keeps the town's curves for the comparison test.
java -cp "$cp" org.openstreetmap.osmosis.core.Osmosis -q --rx file="$osm" \
  --mw file="$root/tests/fixtures/maps/town.map" bbox=42.3483,-71.0783,42.3717,-71.0417 \
  simplification-factor=0.1 map-start-position=42.36,-71.06 comment="ComputerHog test town"
echo "wrote tests/fixtures/maps/town.map"

# A street across the edge of two zoom 14 tiles (at longitude -71.0596), written without way
# clipping, so both tiles store the whole way: for the duplicate test.
cat > "$cache/crossing.osm" <<XML
<?xml version="1.0" encoding="UTF-8"?>
<osm version="0.6">
  <bounds minlat="42.355" minlon="-71.065" maxlat="42.365" maxlon="-71.055"/>
  <node id="1" lat="42.36" lon="-71.062" version="1" timestamp="2026-12-15T00:00:00Z"/>
  <node id="2" lat="42.36" lon="-71.057" version="1" timestamp="2026-12-15T00:00:00Z"/>
  <way id="3" version="1" timestamp="2026-12-15T00:00:00Z">
    <nd ref="1"/><nd ref="2"/>
    <tag k="highway" v="residential"/><tag k="name" v="Edge St"/>
  </way>
</osm>
XML
java -cp "$cp" org.openstreetmap.osmosis.core.Osmosis -q --rx file="$cache/crossing.osm" \
  --mw file="$root/tests/fixtures/maps/crossing.map" bbox=42.355,-71.065,42.365,-71.055 way-clipping=false
echo "wrote tests/fixtures/maps/crossing.map"

# Streets around the navigation fixtures, for the simulator's route page screenshots.
bbox=$(python3 "$root/tools/map/nav_area_osm.py" "$root/tests/fixtures" "$cache/nav_area.osm")
java -cp "$cp" org.openstreetmap.osmosis.core.Osmosis -q --rx file="$cache/nav_area.osm" \
  --mw file="$root/tests/fixtures/maps/nav_area.map" bbox="$bbox" comment="ComputerHog navigation test area"
echo "wrote tests/fixtures/maps/nav_area.map"
