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
constexpr double kBehindM = 60;       // the nearby search also looks this far back
constexpr double kTieM = 15;          // another pass of the route this much further counts as a tie
constexpr double kCuePassedM = 20;
constexpr double kHeadingBaseM = 10;
constexpr double kFinishM = 30;
constexpr double kPi = 3.14159265358979323846;
constexpr double kJumpM = 100;          // a whole-route match this far from the expected place...
constexpr double kJumpAgreeM = 60;      // ...is taken only when the next fix agrees within this
constexpr Millis kWrongWayHoldMs = 2000;  // going backwards on three fixes in a row
constexpr Millis kFullSearchEveryMs = 3000;  // while off course
constexpr double kMaxSpeedMps = 25;          // no faster than this along the route between fixes
constexpr double kAgainstDeg = 100;          // a pass this far from the heading runs the other way
constexpr Millis kTurnCheckEveryMs = 2000;   // look for a pass the rider faces at most this often

float bearing_deg(XY a, XY b) {
  double d = std::atan2(b.x - a.x, b.y - a.y) * 180.0 / kPi;
  if (d < 0) d += 360;
  return static_cast<float>(d);
}

float angle_between(float a, float b) {
  const float d = std::fmod(std::abs(a - b), 360.f);
  return d > 180.f ? 360.f - d : d;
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
  loop_ = xy_.size() >= 2 && c_.length_m() > 4 * kFinishM &&
          std::hypot(xy_.front().x - xy_.back().x, xy_.front().y - xy_.back().y) < 2 * kFinishM;
  update_cues();
}

RouteTracker::Match RouteTracker::match_at(XY q, std::size_t i) const {
  const SegmentHit h = nearest_on_segment(xy_[i], xy_[i + 1], q);
  Match m;
  m.seg = i;
  m.off_m = h.dist_m;
  m.at = h.at;
  m.along_m = c_.pts[i].dist_m + (c_.pts[i + 1].dist_m - c_.pts[i].dist_m) * h.t;
  return m;
}

bool RouteTracker::against(const Match& m, std::optional<float> heading_deg) const {
  if (!heading_deg) return false;
  const XY a = xy_[m.seg];
  const XY b = xy_[m.seg + 1];
  if (std::hypot(b.x - a.x, b.y - a.y) < 0.5) return false;
  return angle_between(bearing_deg(a, b), *heading_deg) > kAgainstDeg;
}

RouteTracker::Match RouteTracker::search(XY q, std::size_t lo, std::size_t hi, const Hint& hint) const {
  hi = std::min(hi, xy_.size() - 1);
  Match best;
  for (std::size_t i = lo; i < hi; ++i) {
    const Match m = match_at(q, i);
    if (m.off_m < best.off_m) best = m;
  }
  // Each pass of a place is a local minimum of the distance to the rider. Among passes nearly
  // as close as the best, rank by the hint. A second walk, so nothing is allocated.
  struct Rank {
    bool against;
    bool outside;
    double key;
    bool operator<(const Rank& o) const {
      if (against != o.against) return !against;
      if (outside != o.outside) return !outside;
      return key < o.key;
    }
  };
  const auto rank = [&](const Match& m) {
    const bool outside = hint.window_lo && hint.window_hi &&
                         (m.along_m < *hint.window_lo || m.along_m > *hint.window_hi);
    const double key = hint.expected_along ? std::abs(m.along_m - *hint.expected_along) : m.along_m;
    return Rank{against(m, hint.heading_deg), outside, key};
  };
  Match chosen = best;
  Rank chosen_rank = rank(best);
  std::optional<Match> prev;
  for (std::size_t i = lo; i < hi; ++i) {
    const Match m = match_at(q, i);
    const bool below_prev = !prev || m.off_m <= prev->off_m;
    const bool below_next = i + 1 >= hi || m.off_m <= match_at(q, i + 1).off_m;
    prev = m;
    if (m.off_m > best.off_m + kTieM || !below_prev || !below_next) continue;
    const Rank r = rank(m);
    if (r < chosen_rank) {
      chosen = m;
      chosen_rank = r;
    }
  }
  return chosen;
}

void RouteTracker::on_fix(const GnssFix& f) {
  if (!f.valid || f.hdop > kMaxHdop || xy_.size() < 2) return;
  const XY q = frame_.to_xy(f.pos);
  const bool first = !s_.on_route_known;
  s_.position = f.pos;

  // Heading first, so it can choose between passes: the receiver's course when moving, else
  // the direction of the last 10 m. After a dropout the old travel heading is stale.
  if (last_fix_t_ && f.t - *last_fix_t_ > kFixStaleMs) {
    heading_from_.reset();
    s_.heading_deg.reset();
  }
  if (f.course_deg && f.speed_mps.value_or(0) > 1.f) {
    s_.heading_deg = f.course_deg;
  } else if (!heading_from_) {
    heading_from_ = q;
  } else if (std::hypot(q.x - heading_from_->x, q.y - heading_from_->y) >= kHeadingBaseM) {
    s_.heading_deg = bearing_deg(*heading_from_, q);
    heading_from_ = q;
  }
  const std::optional<float> heading = s_.heading_deg;

  Match m;
  if (first) {
    m = search(q, 0, xy_.size(), Hint{heading, std::nullopt, std::nullopt, std::nullopt});
  } else {
    const double travel = last_q_ ? std::hypot(q.x - last_q_->x, q.y - last_q_->y) : 0;
    const double dt_s = last_fix_t_ ? static_cast<double>(f.t - *last_fix_t_) / 1000.0 : 1.0;
    // Where the rider can be along the route by now: not far behind, at most kMaxSpeedMps on.
    const double window_lo = s_.along_m - kBehindM;
    const double window_hi = s_.along_m + std::max(travel, dt_s * kMaxSpeedMps) + kTieM;
    std::size_t lo = seg_;
    while (lo > 0 && c_.pts[lo].dist_m > window_lo) --lo;
    const double reach = std::max(s_.along_m + kAheadM + travel, window_hi);
    std::size_t hi = seg_ + 1;
    while (hi < xy_.size() && c_.pts[hi].dist_m <= reach) ++hi;
    const double expected = s_.along_m + travel;
    const Hint near{heading, window_lo, window_hi, expected};
    m = search(q, lo, hi + 1, near);
    // Off the nearby route: look along the whole route, at most every few seconds while
    // already off course. A match far from where the rider should be (another leg of a
    // hairpin, a crossing) is taken only when the next fix agrees, so one bad fix can't move
    // the rider 1 km back and call it riding the wrong way.
    const bool full_due = !s_.off_course || !last_full_t_ || f.t - *last_full_t_ >= kFullSearchEveryMs;
    if ((m.off_m > kOffRaiseM || s_.off_course) && full_due) {
      last_full_t_ = f.t;
      const Match full = search(q, 0, xy_.size(), near);
      if (s_.off_course) {
        m = full;
      } else if (full.off_m < m.off_m - 10) {
        const bool jump = std::abs(full.along_m - expected) > kJumpM;
        if (!jump || (pending_jump_ && std::abs(full.along_m - *pending_jump_) < kJumpAgreeM + travel)) {
          m = full;
          pending_jump_.reset();
          if (jump) {
            // Two fixes agree the rider is somewhere else on the route (past a loop's start,
            // say): carry on from there, not as riding backwards.
            best_along_ = min_along_ = start_along_ = m.along_m;
            backwards_since_.reset();
          }
        } else {
          pending_jump_ = full.along_m;
        }
      }
    } else if (m.off_m <= kOffRaiseM) {
      pending_jump_.reset();
    }
    // Facing against the matched pass: if another pass of the same place runs the way the
    // rider is heading (the other leg of an out-and-back, joined on its return or after a
    // dropout), move to it. Riding back along a road the route uses once finds no such pass
    // and stays wrong way.
    if (m.off_m <= kOffRaiseM && against(m, heading) &&
        (!last_turn_check_t_ || f.t - *last_turn_check_t_ >= kTurnCheckEveryMs)) {
      last_turn_check_t_ = f.t;
      const Match other = search(q, 0, xy_.size(), Hint{heading, std::nullopt, std::nullopt, expected});
      if (!against(other, heading) && other.off_m <= m.off_m + kTieM) m = other;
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
    best_along_ = min_along_ = start_along_ = m.along_m;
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
        if (!backwards_since_) backwards_since_ = f.t;
        if (f.t - *backwards_since_ >= kWrongWayHoldMs) {
          s_.wrong_way = true;
          min_along_ = m.along_m;
          backwards_since_.reset();
        }
      } else {
        backwards_since_.reset();
      }
    }
  }

  const XY end = xy_.back();
  // Joining a loop (or an out-and-back) just before its start is not finishing it: a quarter
  // of it must be ridden first.
  const bool rode_enough = !loop_ || m.along_m - start_along_ >= 0.25 * c_.length_m();
  s_.finished = s_.finished || (rode_enough && m.along_m >= 0.9 * c_.length_m() &&
                                std::hypot(q.x - end.x, q.y - end.y) < kFinishM);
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
