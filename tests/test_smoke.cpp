#include <doctest/doctest.h>

#include "core/util/time.hpp"

TEST_CASE("stale threshold is three seconds") { CHECK(hog::kStaleMs == 3000); }
