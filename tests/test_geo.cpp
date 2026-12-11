#include <doctest/doctest.h>

#include "core/util/geo.hpp"

TEST_CASE("one degree of latitude") {
  CHECK(hog::haversine_m({0, 0}, {1, 0}) == doctest::Approx(111195.08).epsilon(1e-6));
}

TEST_CASE("offset north round trips") {
  hog::LatLon p{45.0, 7.0};
  CHECK(hog::haversine_m(p, hog::offset_north_m(p, 1234.5)) ==
        doctest::Approx(1234.5).epsilon(1e-9));
}

TEST_CASE("bearings") {
  CHECK(hog::initial_bearing_deg({0, 0}, {1, 0}) == doctest::Approx(0.0));
  CHECK(hog::initial_bearing_deg({0, 0}, {0, 1}) == doctest::Approx(90.0));
  CHECK(hog::initial_bearing_deg({0, 0}, {-1, 0}) == doctest::Approx(180.0));
  CHECK(hog::initial_bearing_deg({0, 1}, {0, 0}) == doctest::Approx(270.0));
}

TEST_CASE("identical points") { CHECK(hog::haversine_m({10, 10}, {10, 10}) == 0.0); }
