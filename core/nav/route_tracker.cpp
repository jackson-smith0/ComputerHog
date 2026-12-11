#include "core/nav/route_tracker.hpp"

#include <algorithm>
#include <cmath>

#include "core/nav/cues.hpp"

namespace hog {
namespace {

constexpr double kOffRaiseM = 50;
constexpr Millis kOffRaiseMs = 5000;
constexpr double kOffClearM = 30;
constexpr double kWrongWayM = 100;
constexpr double kWrongWayClearM = 20;
constexpr Millis kFixStaleMs = 3000;
constexpr float kMaxHdop = 5.f;
constexpr double kAheadM = 300;
constexpr std::size_t kBehindSegs = 5;
constexpr double kTieM = 15;          // another pass of the route this much further counts as a tie
constexpr double kCuePassedM = 20;
constexpr double kHeadingBaseM = 10;
constexpr double kFinishM = 30;
constexpr double kPi = 3.14159265358979323846;

float bearing_deg(XY a, XY b) {
  double d = std::atan2(b.x - a.x, b.y - a.y) * 180.0 / kPi;
  if (d < 0) d += 360;
  return static_cast<float>(d);
}

}  // namespace

RouteTracker::RouteTracker(Course c) : c_(std::move(c)) {
  ensure_cues(c_);
  if (c_.pts.empty()) return;
  frame_ = LocalFrame(c_.pts.front().pos);
  for (const auto& p : c_.pts) xy_.push_back(frame_.to_xy(p.pos));
  // Cumulative climbing with the same 2 m hysteresis as the course totals.
  ascent_at_.assign(c_.pts.size(), 0.f);
  if (c_.has_elevation) {
    std::optional<float> ref;
    float total = 0;
    for (std::size_t i = 0; i < c_.pts.size(); ++i) {
      if (const auto e = c_.pts[i].ele_m) {
        if (!ref) ref = e;
        const float diff = *e - *ref;
        if (diff >= 2.f) {
          total += diff;
          ref = e;
        } else if (diff <= -2.f) {
          ref = e;
        }
      }
      ascent_at_[i] = total;
    }
    total_ascent_ = total;
  }
  s_.remaining_m = c_.length_m();
  s_.ascent_remaining_m = total_ascent_;
  update_cues();
}

RouteTracker::Match RouteTracker::search(XY q, std::size_t lo, std::size_t hi,
                                         std::optional<double> expected_along) const {
  std::vector<Match> hits;
  Match best;
  for (std::size_t i = lo; i < hi && i + 1 < xy_.size(); ++i) {
    const SegmentHit h = nearest_on_segment(xy_[i], xy_[i + 1], q);
    Match m;
    m.seg = i;
    m.off_m = h.dist_m;
    m.at = h.at;
    m.along_m = c_.pts[i].dist_m + (c_.pts[i + 1].dist_m - c_.pts[i].dist_m) * h.t;
    hits.push_back(m);
    if (m.off_m < best.off_m) best = m;
  }
  // Where the route passes the same place more than once (out-and-back, crossings, a loop's
  // start and end), each pass is a local minimum of the distance to the rider. Among passes
  // nearly as close as the best, stay on the one nearest where the rider is expected to be;
  // on the first fix take the earliest.
  Match chosen = best;
  for (std::size_t k = 0; k < hits.size(); ++k) {
    const Match& m = hits[k];
    if (m.off_m > best.off_m + kTieM) continue;
    const bool local_min = (k == 0 || m.off_m <= hits[k - 1].off_m) && (k + 1 == hits.size() || m.off_m <= hits[k + 1].off_m);
    if (!local_min) continue;
    const bool better = !expected_along ? m.along_m < chosen.along_m
                                        : std::abs(m.along_m - *expected_along) < std::abs(chosen.along_m - *expected_along);
    if (better) chosen = m;
  }
  return chosen;
}

void RouteTracker::on_fix(const GnssFix& f) {
  if (!f.valid || f.hdop > kMaxHdop || xy_.size() < 2) return;
  const XY q = frame_.to_xy(f.pos);
  const bool first = !s_.on_route_known;
  s_.position = f.pos;

  Match m;
  if (first) {
    m = search(q, 0, xy_.size(), std::nullopt);
  } else {
    const double travel = last_q_ ? std::hypot(q.x - last_q_->x, q.y - last_q_->y) : 0;
    const std::size_t lo = seg_ > kBehindSegs ? seg_ - kBehindSegs : 0;
    const double reach = s_.along_m + kAheadM + travel;
    std::size_t hi = seg_ + 1;
    while (hi < xy_.size() && c_.pts[hi].dist_m <= reach) ++hi;
    m = search(q, lo, hi + 1, s_.along_m + travel);
    if (m.off_m > kOffRaiseM || s_.off_course) {
      const Match full = search(q, 0, xy_.size(), s_.along_m + travel);
      if (full.off_m < m.off_m - 10 || s_.off_course) m = full;
    }
  }

  seg_ = m.seg;
  s_.on_route_known = true;
  s_.along_m = m.along_m;
  s_.off_m = m.off_m;
  s_.remaining_m = std::max(0.0, c_.length_m() - m.along_m);
  {
    const std::size_t i = m.seg;
    const double seg = c_.pts[i + 1].dist_m - c_.pts[i].dist_m;
    const double t = seg > 0 ? (m.along_m - c_.pts[i].dist_m) / seg : 0;
    const float done = ascent_at_[i] + static_cast<float>((ascent_at_[i + 1] - ascent_at_[i]) * t);
    s_.ascent_remaining_m = std::max(0.f, total_ascent_ - done);
  }
  s_.bearing_to_route_deg = bearing_deg(q, m.at);

  // Heading: the receiver's course when moving, else the direction of the last 10 m.
  if (f.course_deg && f.speed_mps.value_or(0) > 1.f) {
    s_.heading_deg = f.course_deg;
  } else if (!heading_from_) {
    heading_from_ = q;
  } else if (std::hypot(q.x - heading_from_->x, q.y - heading_from_->y) >= kHeadingBaseM) {
    s_.heading_deg = bearing_deg(*heading_from_, q);
    heading_from_ = q;
  }

  // Off course, with hysteresis; the 5 s timer runs in tick().
  if (m.off_m > kOffRaiseM) {
    if (!far_since_) far_since_ = f.t;
  } else {
    far_since_.reset();
    if (m.off_m < kOffClearM && s_.off_course) {
      s_.off_course = false;
      best_along_ = m.along_m;  // rejoining anywhere is progress, not riding backwards
    }
  }

  // Wrong way, only while on the route.
  if (first) {
    best_along_ = min_along_ = m.along_m;
  } else if (!s_.off_course && m.off_m < kOffClearM) {
    if (s_.wrong_way) {
      min_along_ = std::min(min_along_, m.along_m);
      if (m.along_m > min_along_ + kWrongWayClearM) {
        s_.wrong_way = false;
        best_along_ = m.along_m;
      }
    } else {
      best_along_ = std::max(best_along_, m.along_m);
      if (best_along_ - m.along_m >= kWrongWayM) {
        s_.wrong_way = true;
        min_along_ = m.along_m;
      }
    }
  }

  const XY end = xy_.back();
  s_.finished = s_.finished ||
                (m.along_m >= 0.9 * c_.length_m() && std::hypot(q.x - end.x, q.y - end.y) < kFinishM);
  last_q_ = q;
  last_fix_t_ = f.t;
  update_cues();
}

void RouteTracker::tick(Millis now) {
  if (!last_fix_t_ || now - *last_fix_t_ > kFixStaleMs) return;  // GPS dropout: alerts frozen
  if (far_since_ && now - *far_since_ >= kOffRaiseMs && !s_.off_course) {
    s_.off_course = true;
    s_.wrong_way = false;
  }
}

void RouteTracker::update_cues() {
  s_.next_cue = nullptr;
  s_.cue_after = nullptr;
  for (std::size_t i = 0; i < c_.cues.size(); ++i) {
    if (c_.cues[i].dist_m > s_.along_m - kCuePassedM) {
      s_.next_cue = &c_.cues[i];
      s_.to_next_cue_m = c_.cues[i].dist_m - s_.along_m;
      if (i + 1 < c_.cues.size()) s_.cue_after = &c_.cues[i + 1];
      return;
    }
  }
}

}  // namespace hog
