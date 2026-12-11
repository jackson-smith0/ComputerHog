#include <doctest/doctest.h>

#include "core/util/time.hpp"

TEST_CASE("stale threshold is three seconds") { CHECK(hog::kStaleMs == 3000); }

TEST_CASE("civil time from unix seconds") {
  constexpr auto c = hog::civil_from_unix(1700000000);
  static_assert(c.year == 2023 && c.month == 11 && c.day == 14);
  CHECK(c.hour == 22);
  CHECK(c.minute == 13);
  CHECK(c.second == 20);
  CHECK(c.weekday == 2);  // Tuesday
  const auto leap = hog::civil_from_unix(951782400);  // 2000-02-29
  CHECK(leap.month == 2);
  CHECK(leap.day == 29);
}
