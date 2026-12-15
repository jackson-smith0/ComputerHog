#include <doctest/doctest.h>

#include <array>

#include "core/ride/stats.hpp"

using namespace hog;

TEST_CASE("constant 200 W gives NP 200, IF 0.8, TSS 64 per hour at FTP 250") {
  PowerStats p;
  for (int i = 0; i < 3600; ++i) p.add_second(200, true);
  CHECK(*p.normalized() == 200);
  CHECK(*p.average() == 200);
  CHECK(*p.maximum() == 200);
  CHECK(*p.intensity_factor(250) == doctest::Approx(0.8f));
  CHECK(*p.tss(250) == doctest::Approx(64.0f));
  CHECK(p.kilojoules() == doctest::Approx(720.0));
}

TEST_CASE("NP exceeds average for variable power") {
  PowerStats p;
  for (int i = 0; i < 1200; ++i) p.add_second((i / 30) % 2 == 0 ? 400 : 0, true);
  CHECK(*p.average() == 200);
  CHECK(*p.normalized() > 250);
  CHECK(*p.maximum() == 400);
}

TEST_CASE("dropouts are skipped, coasting zeros count") {
  PowerStats p;
  for (int i = 0; i < 10; ++i) p.add_second(300, true);
  for (int i = 0; i < 5; ++i) p.add_second(std::nullopt, true);
  CHECK_FALSE(p.avg_3s().has_value());
  CHECK_FALSE(p.avg_10s().has_value());
  for (int i = 0; i < 10; ++i) p.add_second(0, true);
  CHECK(*p.average() == 150);
  CHECK(*p.avg_3s() == 0);
}

TEST_CASE("rolling averages use the most recent present samples") {
  PowerStats p;
  p.add_second(100, true);
  p.add_second(200, true);
  p.add_second(300, true);
  p.add_second(400, true);
  CHECK(*p.avg_3s() == 300);
  CHECK(*p.avg_10s() == 250);
}

TEST_CASE("live averages work before the ride starts, totals do not") {
  PowerStats p;
  for (int i = 0; i < 3; ++i) p.add_second(200, false);
  CHECK(*p.avg_3s() == 200);
  CHECK_FALSE(p.average().has_value());
  CHECK_FALSE(p.maximum().has_value());
  CHECK(p.kilojoules() == 0.0);
}

TEST_CASE("NP empty before 30 samples") {
  PowerStats p;
  for (int i = 0; i < 29; ++i) p.add_second(200, true);
  CHECK_FALSE(p.normalized().has_value());
  CHECK_FALSE(p.tss(250).has_value());
  p.add_second(200, true);
  CHECK(*p.normalized() == 200);
}

TEST_CASE("long ride does not lose precision") {
  PowerStats p;
  for (int i = 0; i < 36000; ++i) p.add_second(250, true);
  CHECK(p.kilojoules() == 9000.0);
  CHECK(*p.normalized() == 250);
  CHECK(*p.tss(250) == doctest::Approx(1000.0f));
}

TEST_CASE("hr average and max ignore stale seconds") {
  HeartRateStats h;
  h.add_second(140, true);
  h.add_second(150, true);
  h.add_second(std::nullopt, true);
  h.add_second(160, true);
  h.add_second(190, false);
  CHECK(*h.average() == 150);
  CHECK(*h.maximum() == 160);
}

TEST_CASE("empty stats") {
  HeartRateStats h;
  CadenceStats c;
  PowerStats p;
  CHECK_FALSE(h.average().has_value());
  CHECK_FALSE(c.average().has_value());
  CHECK_FALSE(p.average().has_value());
  CHECK_FALSE(p.avg_3s().has_value());
}

TEST_CASE("cadence average excludes zeros") {
  CadenceStats c;
  c.add_second(90.f, true);
  c.add_second(0.f, true);
  c.add_second(90.f, true);
  c.add_second(0.f, true);
  CHECK(*c.average() == 90);
}

TEST_CASE("zone_index") {
  std::array<int, 4> hr{60, 70, 80, 90};
  CHECK(zone_index(150, 190, hr) == 2);
  CHECK(zone_index(100, 190, hr) == 0);
  CHECK(zone_index(185, 190, hr) == 4);
  std::array<int, 6> pw{55, 75, 90, 105, 120, 150};
  CHECK(zone_index(260, 250, pw) == 3);
  CHECK(zone_index(500, 250, pw) == 6);
}

TEST_CASE("rolling averages after a dropout leave out the power from before it") {
  PowerStats p;
  for (int i = 0; i < 10; ++i) p.add_second(300, true);
  p.add_second(std::nullopt, true);
  p.add_second(100, true);
  CHECK(*p.avg_3s() == 100);
  CHECK(*p.avg_10s() == 100);
  p.add_second(200, true);
  CHECK(*p.avg_3s() == 150);
  CHECK(*p.average() == 275);  // the ride average still counts every present second
}

TEST_CASE("zone gauge: each heart rate zone gets a fifth of the arc") {
  const std::array<int, 4> upper{60, 70, 80, 90};
  CHECK(zone_gauge(80, 200, upper, 50, 100) == doctest::Approx(0.0));    // 40 %: below zone 1
  CHECK(zone_gauge(100, 200, upper, 50, 100) == doctest::Approx(0.0));   // 50 %
  CHECK(zone_gauge(110, 200, upper, 50, 100) == doctest::Approx(0.1));   // half way up zone 1
  CHECK(zone_gauge(120, 200, upper, 50, 100) == doctest::Approx(0.2));   // zone 2 starts
  CHECK(zone_gauge(150, 200, upper, 50, 100) == doctest::Approx(0.5));   // middle of zone 3
  CHECK(zone_gauge(190, 200, upper, 50, 100) == doctest::Approx(0.9));   // 95 %, zone 5
  CHECK(zone_gauge(200, 200, upper, 50, 100) == doctest::Approx(1.0));
  CHECK(zone_gauge(230, 200, upper, 50, 100) == doctest::Approx(1.0));   // above max stays at the end
  CHECK(zone_gauge(150, 0, upper, 50, 100) == doctest::Approx(0.0));     // no max heart rate
}
