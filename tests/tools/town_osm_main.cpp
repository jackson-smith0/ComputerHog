// Writes the map test town (tests/map_fixtures.cpp) as OpenStreetMap XML: town_osm <out.osm>.
#include <cstdio>

#include "tests/map_fixtures.hpp"

int main(int argc, char** argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: town_osm <out.osm>\n");
    return 2;
  }
  return mapfix::write_town_osm(argv[1]) ? 0 : 1;
}
