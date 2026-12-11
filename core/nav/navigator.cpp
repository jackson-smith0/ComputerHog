#include "core/nav/navigator.hpp"

#include <cmath>

namespace hog {
namespace {

constexpr float kMinEtaSpeedMps = 1.f;
constexpr double kThenGapM = 100;

}  // namespace

Navigator::Navigator(Course c) : tracker_(std::move(c)), climbs_(find_climbs(tracker_.course())) {}

const Climb* Navigator::current_or_next_climb() const {
  const double along = tracker_.state().along_m;
  for (const Climb& cl : climbs_) {
    if (cl.end_m > along) return &cl;
  }
  return nullptr;
}

void Navigator::fill(RideSnapshot& s) const {
  const RouteState& r = tracker_.state();
  s.nav_active = true;
  s.route_finished = r.finished;
  s.off_course = r.off_course;
  s.wrong_way = r.wrong_way;
  s.heading_deg = r.heading_deg;
  s.rider_pos = r.position;
  if (!r.on_route_known) return;
  s.route_along_m = r.along_m;
  s.off_route_m = r.off_m;
  s.bearing_to_route_deg = r.bearing_to_route_deg;
  s.route_remaining_m = r.remaining_m;
  if (course().has_elevation) s.route_ascent_remaining_m = r.ascent_remaining_m;
  if (r.next_cue) {
    s.turn_distance_m = r.to_next_cue_m;
    s.next_cue = r.next_cue->kind;
    s.next_cue_note = r.next_cue->note;
  }
  if (r.cue_after) {
    s.cue_after = r.cue_after->kind;
    if (r.next_cue && r.cue_after->dist_m - r.next_cue->dist_m <= kThenGapM) {
      s.cue_after_gap_m = r.cue_after->dist_m - r.next_cue->dist_m;
    }
  }
  if (s.utc_s && s.avg_speed_mps && *s.avg_speed_mps > kMinEtaSpeedMps) {
    s.eta_utc_s = *s.utc_s + static_cast<std::int64_t>(std::lround(r.remaining_m / *s.avg_speed_mps));
  }
  if (const Climb* cl = current_or_next_climb(); cl && cl->start_m <= r.along_m) {
    s.climb_remaining_m = cl->end_m - r.along_m;
    const auto top = elevation_at(course(), cl->end_m);
    const auto here = elevation_at(course(), r.along_m);
    if (top && here) s.climb_ascent_left_m = std::max(0.f, *top - *here);
  }
}

}  // namespace hog
