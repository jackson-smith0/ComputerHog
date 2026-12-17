#include <doctest/doctest.h>

#include <tuple>
#include <utility>

#include "core/nav/prompter.hpp"

using namespace hog;

namespace {

// A snapshot riding towards a right turn at 5000 m.
RideSnapshot at(double along, double cue_at = 5000, CueKind kind = CueKind::kRight) {
  RideSnapshot s;
  s.nav_active = true;
  s.route_along_m = along;
  s.turn_distance_m = cue_at - along;
  s.next_cue = kind;
  return s;
}

}  // namespace

TEST_CASE("prompter: turn appears at 250 m with one beep, two at 30 m, clears 20 m after") {
  Prompter p;
  Millis t = 0;
  CHECK(p.update(at(4700), t += 1000) == 0);
  CHECK(p.prompt().alert == NavAlert::kNone);
  CHECK(p.update(at(4752), t += 1000) == 1);
  CHECK(p.prompt().alert == NavAlert::kTurn);
  CHECK(p.prompt().kind == CueKind::kRight);
  CHECK(p.prompt().distance_m == doctest::Approx(248));
  CHECK(p.update(at(4900), t += 1000) == 0);
  CHECK(p.update(at(4972), t += 1000) == 2);
  CHECK(p.update(at(5010), t += 1000) == 0);
  CHECK(p.prompt().alert == NavAlert::kTurn);
  CHECK(p.prompt().distance_m == 0);  // past the turn shows 0, never negative
  // The tracker moves to the next cue 20 m after the turn.
  CHECK(p.update(at(5022, 9000, CueKind::kLeft), t += 1000) == 0);
  CHECK(p.prompt().alert == NavAlert::kNone);
}

TEST_CASE("prompter: each threshold beeps once even when distance wobbles around it") {
  Prompter p;
  Millis t = 0;
  int beeps = 0;
  for (double d : {251.0, 249.0, 252.0, 248.0, 251.0}) beeps += p.update(at(5000 - d), t += 1000);
  CHECK(beeps == 1);
}

TEST_CASE("prompter: gps jump straight to 25 m gives the two beeps only") {
  Prompter p;
  Millis t = 0;
  CHECK(p.update(at(4600), t += 1000) == 0);
  CHECK(p.update(at(4975), t += 1000) == 2);
  CHECK(p.update(at(4985), t += 1000) == 0);
}

TEST_CASE("prompter: off course overrides a turn and beeps twice") {
  Prompter p;
  Millis t = 0;
  p.update(at(4800), t += 1000);
  RideSnapshot s = at(4800);
  s.off_course = true;
  s.off_route_m = 120;
  s.bearing_to_route_deg = 270.f;
  s.heading_deg = 90.f;
  CHECK(p.update(s, t += 1000) == 2);
  CHECK(p.prompt().alert == NavAlert::kOffCourse);
  CHECK(p.prompt().distance_m == doctest::Approx(120));
  CHECK(p.prompt().pointer_deg == doctest::Approx(180));
  CHECK(p.update(s, t += 1000) == 0);  // beeps only when raised
}

TEST_CASE("prompter: wrong way beeps twice and shows") {
  Prompter p;
  RideSnapshot s = at(3000);
  s.wrong_way = true;
  CHECK(p.update(s, 1000) == 2);
  CHECK(p.prompt().alert == NavAlert::kWrongWay);
}

TEST_CASE("prompter: back on course shows for 3 s") {
  Prompter p;
  RideSnapshot s = at(3000);
  s.off_course = true;
  p.update(s, 1000);
  s.off_course = false;
  CHECK(p.update(s, 2000) == 0);
  CHECK(p.prompt().alert == NavAlert::kBackOnCourse);
  p.update(s, 4000);
  CHECK(p.prompt().alert == NavAlert::kBackOnCourse);
  p.update(s, 5000);
  CHECK(p.prompt().alert == NavAlert::kNone);
}

TEST_CASE("prompter: finish shows for 5 s with one beep") {
  Prompter p;
  RideSnapshot s = at(20990, 21000, CueKind::kFinish);
  s.route_finished = true;
  CHECK(p.update(s, 1000) >= 1);
  CHECK(p.prompt().alert == NavAlert::kFinished);
  CHECK(p.update(s, 2000) == 0);
  p.update(s, 7000);
  CHECK(p.prompt().alert != NavAlert::kFinished);
}

TEST_CASE("prompter: close turns show then") {
  Prompter p;
  RideSnapshot s = at(4800);
  s.cue_after = CueKind::kLeft;
  s.cue_after_gap_m = 60;
  p.update(s, 1000);
  REQUIRE(p.prompt().then_kind.has_value());
  CHECK(*p.prompt().then_kind == CueKind::kLeft);
}

TEST_CASE("prompter: pointer is relative to heading") {
  Prompter p;
  RideSnapshot s = at(3000);
  s.off_course = true;
  s.bearing_to_route_deg = 90.f;
  s.heading_deg = 45.f;
  p.update(s, 1000);
  CHECK(p.prompt().pointer_deg == doctest::Approx(45));
  s.bearing_to_route_deg = 10.f;
  s.heading_deg = 350.f;
  p.update(s, 2000);
  CHECK(p.prompt().pointer_deg == doctest::Approx(20));
  s.heading_deg.reset();
  p.update(s, 3000);
  CHECK(p.prompt().pointer_deg == doctest::Approx(10));  // no heading: north-up bearing
}

TEST_CASE("prompter: nothing without a route") {
  Prompter p;
  RideSnapshot s;
  CHECK(p.update(s, 1000) == 0);
  CHECK(p.prompt().alert == NavAlert::kNone);
}

TEST_CASE("prompter: cue note is carried") {
  Prompter p;
  RideSnapshot s = at(4800);
  s.next_cue_note = "Main St";
  p.update(s, 1000);
  CHECK(p.prompt().note == "Main St");
}

TEST_CASE("prompter: GPS jitter between two close cues beeps each cue only once") {
  // Cues at 5000 m and 5040 m. The tracker moves on 20 m after a cue, so jitter around 5020 m
  // swaps the next cue between them.
  Prompter p;
  Millis t = 0;
  int beeps = 0;
  for (double along = 4700; along < 5015; along += 5) beeps += p.update(at(along), t += 1000);
  CHECK(beeps == 3);  // 1 at 250 m, 2 at 30 m
  for (int i = 0; i < 20; ++i) {
    const double along = 5018 + (i % 2 ? 4 : -4);
    const bool past_first = along > 5020;
    beeps += p.update(past_first ? at(along, 5040, CueKind::kLeft) : at(along), t += 1000);
  }
  for (double along = 5025; along < 5060; along += 5) beeps += p.update(at(along, 5040, CueKind::kLeft), t += 1000);
  // The second cue only shows once the first is 20 m behind, already within 30 m of it: its two
  // near beeps, once.
  CHECK(beeps == 5);
}

TEST_CASE("prompter: after riding the wrong way an earlier cue beeps again") {
  Prompter p;
  Millis t = 0;
  int beeps = 0;
  for (double along = 4700; along < 5015; along += 10) beeps += p.update(at(along), t += 1000);
  REQUIRE(beeps == 3);
  RideSnapshot wrong = at(4800);
  wrong.wrong_way = true;
  CHECK(p.update(wrong, t += 1000) == 2);
  beeps = 0;
  for (double along = 4790; along < 5015; along += 10) beeps += p.update(at(along), t += 1000);
  CHECK(beeps == 3);
}

TEST_CASE("prompter: reset forgets the old route") {
  Prompter p;
  RideSnapshot off = at(1000);
  off.off_course = true;
  p.update(off, 1000);
  p.reset();
  // A new route with the rider on it: no "back on course".
  p.update(at(100, 9000), 2000);
  CHECK(p.prompt().alert == NavAlert::kNone);
}

TEST_CASE("prompter: a cue ridden again after the route position moves back beeps again") {
  // A figure 8 matched onto its first loop again, or a move to the other leg: the position goes
  // back 400 m without an off course or wrong way alert, and the turn is ridden again.
  Prompter p;
  Millis t = 0;
  int first = 0;
  for (double a = 4700; a <= 5010; a += 10) first += p.update(at(a), t += 1000);
  CHECK(first == 3);
  int again = 0;
  for (double a = 4610; a <= 5010; a += 10) again += p.update(at(a), t += 1000);
  CHECK(again == 3);
}

namespace {

RideSnapshot at_speed(double along, float mps) {
  RideSnapshot s = at(along);
  s.speed_mps = mps;
  return s;
}

// Route position of the first beep and of the two beeps, riding to the turn at 5000 m in 1 m
// steps at a steady speed.
std::pair<double, double> beep_points(float mps) {
  Prompter p;
  Millis t = 0;
  double first = -1, second = -1;
  for (double along = 4400; along <= 5000; along += 1) {
    const int b = p.update(at_speed(along, mps), t += 100);
    if (b == 1 && first < 0) first = along;
    if (b == 2 && second < 0) second = along;
  }
  return {5000 - first, 5000 - second};
}

}  // namespace

TEST_CASE("prompter: with a speed the turn sounds about 15 s and 4 s before the turn") {
  // 30 km/h: 125 m and 33 m.
  auto [ahead, now] = beep_points(30 / 3.6f);
  CHECK(ahead == doctest::Approx(125).epsilon(0.01));
  CHECK(now == doctest::Approx(33).epsilon(0.02));
  // Slow: no closer than 100 m and 20 m.
  std::tie(ahead, now) = beep_points(10 / 3.6f);
  CHECK(ahead == doctest::Approx(100));
  CHECK(now == doctest::Approx(20));
  // Fast descent, 72 km/h: 300 m (the banner shows from there too) and 60 m.
  std::tie(ahead, now) = beep_points(20.0f);
  CHECK(ahead == doctest::Approx(300));
  CHECK(now == doctest::Approx(60));
  // Faster still: no further than 400 m.
  std::tie(ahead, now) = beep_points(40.0f);
  CHECK(ahead == doctest::Approx(400));
}

TEST_CASE("prompter: with a speed the banner still shows from 250 m, quiet until the warning") {
  Prompter p;
  Millis t = 0;
  CHECK(p.update(at_speed(4760, 25 / 3.6f), t += 1000) == 0);  // 240 m at 25 km/h
  CHECK(p.prompt().alert == NavAlert::kTurn);
  CHECK(p.update(at_speed(4900, 25 / 3.6f), t += 1000) == 1);  // 100 m: within 15 s
  CHECK(p.update(at_speed(4950, 25 / 3.6f), t += 1000) == 0);
  CHECK(p.update(at_speed(4975, 25 / 3.6f), t += 1000) == 2);  // 25 m: within 4 s
}

TEST_CASE("prompter: stopped at a light, the warning waits until 100 m") {
  Prompter p;
  Millis t = 0;
  CHECK(p.update(at_speed(4800, 0.f), t += 1000) == 0);
  CHECK(p.update(at_speed(4905, 0.f), t += 1000) == 1);
}
