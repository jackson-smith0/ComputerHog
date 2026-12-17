#include "core/nav/prompter.hpp"

#include <algorithm>
#include <cmath>

namespace hog {
namespace {

constexpr double kShowM = 250;
constexpr double kNearM = 30;
// With a known speed the warnings come by time instead: the first about 15 s before the turn
// (100 to 400 m), the second about 4 s before it (20 to 60 m).
constexpr double kAheadS = 15;
constexpr double kAheadMinM = 100;
constexpr double kAheadMaxM = 400;
constexpr double kNowS = 4;
constexpr double kNowMinM = 20;
constexpr double kNowMaxM = 60;
constexpr Millis kBackMs = 3000;
constexpr Millis kFinishMs = 5000;
constexpr double kBackJumpM = 100;  // the route position moving back this far forgets the beeps

// True when the cue at route distance `b` is at or before the furthest cue that beeped.
bool beeped(const std::optional<double>& upto, double b) { return upto && b < *upto + 1.0; }

float relative(float bearing, std::optional<float> heading) {
  if (!heading) return bearing;
  float d = bearing - *heading;
  while (d > 180.f) d -= 360.f;
  while (d <= -180.f) d += 360.f;
  return d;
}

}  // namespace

int Prompter::update(const RideSnapshot& s, Millis now) {
  p_ = NavPrompt{};
  if (!s.nav_active) {
    was_off_ = was_wrong_ = was_finished_ = false;
    last_along_.reset();
    back_until_.reset();
    finish_until_.reset();
    return 0;
  }
  int beeps = 0;
  const bool moved_back = last_along_ && s.route_along_m < *last_along_ - kBackJumpM;
  last_along_ = s.route_along_m;
  if ((s.off_course && !was_off_) || (s.wrong_way && !was_wrong_) || moved_back) {
    // The rider may come back to the route before cues that already beeped.
    beeped_far_.reset();
    beeped_near_.reset();
  }
  if (s.off_course && !was_off_) beeps = 2;
  if (!s.off_course && was_off_) back_until_ = now + kBackMs;
  if (s.wrong_way && !was_wrong_ && !s.off_course) beeps = 2;
  if (s.route_finished && !was_finished_) {
    finish_until_ = now + kFinishMs;
    beeps = std::max(beeps, 1);
  }
  was_off_ = s.off_course;
  was_wrong_ = s.wrong_way;
  was_finished_ = s.route_finished;

  const float pointer = relative(s.bearing_to_route_deg.value_or(0.f), s.heading_deg);
  if (s.off_course) {
    p_.alert = NavAlert::kOffCourse;
    p_.distance_m = s.off_route_m;
    p_.pointer_deg = pointer;
    return beeps;
  }
  if (s.wrong_way) {
    p_.alert = NavAlert::kWrongWay;
    p_.pointer_deg = pointer;
    return beeps;
  }
  if (back_until_ && now < *back_until_) {
    p_.alert = NavAlert::kBackOnCourse;
    return beeps;
  }
  back_until_.reset();
  if (finish_until_ && now < *finish_until_) {
    p_.alert = NavAlert::kFinished;
    return beeps;
  }

  double ahead_m = kShowM;
  double near_m = kNearM;
  if (s.speed_mps) {
    const double v = std::max(0.0, static_cast<double>(*s.speed_mps));
    ahead_m = std::clamp(v * kAheadS, kAheadMinM, kAheadMaxM);
    near_m = std::clamp(v * kNowS, kNowMinM, kNowMaxM);
  }
  if (s.turn_distance_m && s.next_cue && *s.turn_distance_m <= std::max(kShowM, ahead_m)) {
    const double d = *s.turn_distance_m;
    const double cue_at = s.route_along_m + d;
    p_.alert = NavAlert::kTurn;
    p_.kind = *s.next_cue;
    p_.distance_m = d < 0 ? 0 : d;
    p_.note = s.next_cue_note;
    if (s.cue_after_gap_m && s.cue_after) p_.then_kind = s.cue_after;
    if (d <= near_m && !beeped(beeped_near_, cue_at)) {
      beeped_near_ = beeped_far_ = cue_at;
      beeps = std::max(beeps, 2);
    } else if (d <= ahead_m && !beeped(beeped_far_, cue_at) && !beeped(beeped_near_, cue_at)) {
      beeped_far_ = cue_at;
      beeps = std::max(beeps, 1);
    }
  }
  return beeps;
}

}  // namespace hog
