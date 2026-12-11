#include <doctest/doctest.h>

#include <cmath>
#include <fstream>
#include <sstream>
#include <string>

#include "core/io/gpx.hpp"
#include "core/replay/replay.hpp"
#include "core/ride/ride_engine.hpp"

namespace {

std::vector<hog::TrackPoint> load_synthetic() {
  std::ifstream in(std::string(HOG_FIXTURE_DIR) + "/synthetic_ride.gpx");
  std::stringstream ss;
  ss << in.rdbuf();
  return hog::parse_gpx_track(ss.str());
}

}  // namespace

TEST_CASE("replay duration and finish") {
  auto pts = load_synthetic();
  REQUIRE(pts.size() == 1801);
  hog::Replay r{pts};
  CHECK(r.duration_ms() == 1800000);
  CHECK_FALSE(r.finished());
  hog::RideEngine e{hog::UserProfile{}};
  r.advance_to(1800000, e);
  CHECK(r.finished());
}

TEST_CASE("replay of synthetic ride matches known totals") {
  auto pts = load_synthetic();
  REQUIRE(pts.size() == 1801);

  double power_sum = 0;
  int power_n = 0;
  // Averages leave out auto-paused time, so the 60 stopped seconds (0 W) do not count.
  for (const auto& p : pts) {
    if (p.power && *p.power > 0) {
      power_sum += *p.power;
      ++power_n;
    }
  }
  const double mean_power = power_sum / power_n;

  hog::RideEngine e{hog::UserProfile{}};
  hog::Replay r{pts};
  e.start(0);
  for (hog::Millis t = 0; t <= 1800000; t += 1000) {
    r.advance_to(t, e);
    e.tick(t);
  }
  const auto& s = e.snapshot();
  CHECK(s.distance_m == doctest::Approx(13200.0).epsilon(0.005));
  CHECK(s.ascent_m >= 110.0);
  CHECK(s.ascent_m <= 122.0);
  CHECK(s.descent_m >= 110.0);
  CHECK(s.descent_m <= 122.0);
  CHECK(s.moving_ms >= 1735000);
  CHECK(s.moving_ms <= 1745000);
  REQUIRE(s.avg_power.has_value());
  CHECK(std::abs(*s.avg_power - mean_power) <= 1.0);
  REQUIRE(s.max_speed_mps.has_value());
  CHECK(*s.max_speed_mps * 3.6 == doctest::Approx(36.0).epsilon(0.1 / 36.0));
}
