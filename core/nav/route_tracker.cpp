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
constexpr double kVertexM = 12;              // this near a vertex, both segments must run against
// Moving to another pass because the rider faces against this one: only just after joining,
// facing the same way (within kSteadyDeg) on kTurnFixes fixes over kTurnMs, at kTurnSpeedMps.
constexpr int kTurnFixes = 3;
constexpr Millis kTurnMs = 5000;
constexpr float kTurnSpeedMps = 2.5f;
constexpr float kSteadyDeg = 30;
constexpr double kTurnWithinM = 100;         // ridden less than this along the route since joining
constexpr Millis kFreshHeadingMs = 2500;
constexpr double kShortcutM = 1000;  // turning back this short of an out-and-back's tip skips ahead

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
  const auto seg_against = [&](std::size_t i) {
    const XY a = xy_[i];
    const XY b = xy_[i + 1];
    if (std::hypot(b.x - a.x, b.y - a.y) < 0.5) return true;  // no direction: no objection
    return angle_between(bearing_deg(a, b), *heading_deg) > kAgainstDeg;
  };
  if (!seg_against(m.seg)) return false;
  const std::size_t i = m.seg;
  // Every segment within kVertexM of the matched point, on either side, must run against too.
  for (std::size_t j = i; j > 0 && m.along_m - c_.pts[j].dist_m < kVertexM; --j) {
    if (!seg_against(j - 1)) return false;
  }
  for (std::size_t j = i + 1; j + 1 < xy_.size() && c_.pts[j].dist_m - m.along_m < kVertexM; ++j) {
    if (!seg_against(j)) return false;
  }
  return true;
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
    double outside;  // how far outside the window, 0 inside it
    bool against;
    double key;
    bool operator<(const Rank& o) const {
      if (outside != o.outside) return outside < o.outside;
      if (against != o.against) return !against;
      return key < o.key;
    }
  };
  const auto rank = [&](const Match& m) {
    double outside = 0;
    if (hint.window_lo && hint.window_hi) {
      outside = std::max({0.0, *hint.window_lo - m.along_m, m.along_m - *hint.window_hi});
    }
    const double key = hint.expected_along ? std::abs(m.along_m - *hint.expected_along) : m.along_m;
    return Rank{outside, against(m, hint.heading_deg), key};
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

bool RouteTracker::may_switch(const Match& m, const Match& other, std::optional<float> heading,
                              bool backwards_100m) const {
  if (against(other, heading) || other.off_m > m.off_m + kTieM || other.along_m == m.along_m) return false;
  // Just joined (less than 100 m ridden since): any pass of this place may be the rider's.
  if (best_along_ - start_along_ < kTurnWithinM) return true;
  // Just beyond the furthest point reached: round the route's own turnaround.
  if (other.along_m > m.along_m && std::abs(other.along_m - best_along_) < kTurnWithinM) return true;
  // Just after a dropout long enough to get to the other pass's turnaround and back.
  if (dropout_reach_m_ && std::abs(m.along_m - dropout_along_) < kTurnWithinM &&
      *dropout_reach_m_ >= std::abs(other.along_m - m.along_m) / 2) {
    return true;
  }
  // Having ridden steadily back 100 m: a pass a little ahead (turned back short of the tip).
  return backwards_100m && other.along_m > best_along_ && other.along_m - best_along_ <= kShortcutM;
}

void RouteTracker::switch_to(Match& m, const Match& other) {
  const bool joined = best_along_ - start_along_ < kTurnWithinM;
  m = other;
  pending_turn_.reset();
  against_since_.reset();
  best_along_ = min_along_ = start_along_ = m.along_m;
  if (joined) join_along_ = m.along_m;
  dropout_reach_m_.reset();
  backwards_since_.reset();
  s_.wrong_way = false;
}

void RouteTracker::on_fix(const GnssFix& f) {
  if (!f.valid || f.hdop > kMaxHdop || xy_.size() < 2) return;
  const XY q = frame_.to_xy(f.pos);
  const bool first = !s_.on_route_known;
  s_.position = f.pos;

  // Heading first, so it can choose between passes: the receiver's course when moving, else
  // the direction of the last 10 m. After a dropout the old travel heading is stale.
  const bool after_dropout = last_fix_t_ && f.t - *last_fix_t_ > kFixStaleMs;
  if (after_dropout) {
    heading_from_.reset();
    s_.heading_deg.reset();
  }
  if (f.course_deg && f.speed_mps.value_or(0) > 1.f) {
    s_.heading_deg = f.course_deg;
    heading_t_ = f.t;
  } else if (!heading_from_) {
    heading_from_ = q;
  } else if (std::hypot(q.x - heading_from_->x, q.y - heading_from_->y) >= kHeadingBaseM) {
    s_.heading_deg = bearing_deg(*heading_from_, q);
    heading_from_ = q;
    heading_t_ = f.t;
  }
  // A heading from this fix or the one before, not one held over from a stop.
  const bool fresh_heading = s_.heading_deg && heading_t_ && f.t - *heading_t_ <= kFreshHeadingMs;
  const std::optional<float> heading = s_.heading_deg;
  const double prev_along = s_.along_m;
  bool moved = false;  // taken to another place on the route rather than ridden there

  Match m;
  if (first) {
    m = search(q, 0, xy_.size(), Hint{heading, std::nullopt, std::nullopt, std::nullopt});
  } else {
    const double travel = last_q_ ? std::hypot(q.x - last_q_->x, q.y - last_q_->y) : 0;
    const double dt_s = last_fix_t_ ? static_cast<double>(f.t - *last_fix_t_) / 1000.0 : 1.0;
    // Where the rider can be along the route by now: not far behind, at most kMaxSpeedMps on.
    // After a dropout the rider may have turned round and come back as far as they could go.
    const double window_lo = s_.along_m - (after_dropout ? std::max(kBehindM, dt_s * kMaxSpeedMps) : kBehindM);
    const double window_hi = s_.along_m + std::max(travel, dt_s * kMaxSpeedMps) + kTieM;
    std::size_t lo = seg_;
    while (lo > 0 && c_.pts[lo].dist_m > window_lo) --lo;
    const double reach = std::max(s_.along_m + kAheadM + travel, window_hi);
    std::size_t hi = seg_ + 1;
    while (hi < xy_.size() && c_.pts[hi].dist_m <= reach) ++hi;
    // After a dropout the straight line from the last fix cuts across any turnaround: the
    // receiver's speed over the gap says better how far along the rider has gone.
    const double along_speed = after_dropout && f.speed_mps ? dt_s * *f.speed_mps : 0;
    const double expected = s_.along_m + std::max(travel, along_speed);
    // Only a current heading chooses between passes: one held from 20 m back still points up
    // the outbound leg just after a turnaround.
    const Hint near{fresh_heading ? heading : std::nullopt, window_lo, window_hi, expected};
    m = search(q, lo, hi + 1, near);
    // After a dropout the rider may have come round a turnaround unseen: a pass that runs their
    // way may be taken if they could have got there and back during the gap.
    if (after_dropout) {
      dropout_reach_m_ = dt_s * kMaxSpeedMps;
      dropout_along_ = m.along_m;
    }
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
            moved = true;
          }
        } else {
          pending_jump_ = full.along_m;
        }
      }
    } else if (m.off_m <= kOffRaiseM) {
      pending_jump_.reset();
    }
    // Facing steadily against the matched pass (circular mean of the heading over 5 s, at
    // riding speed): if another pass of the same place runs the way the rider is heading and
    // switching to it is plausible (see may_switch), move to it once two fixes agree. A heading
    // from one noisy fix, circling, or turning round after riding along the route moves nothing.
    const float speed = f.speed_mps.value_or(static_cast<float>(dt_s > 0 ? travel / dt_s : 0));
    const bool steady = fresh_heading && heading && speed >= kTurnSpeedMps && m.off_m <= kOffRaiseM &&
                        !s_.off_course && against(m, heading);
    const double rad = heading ? *heading * kPi / 180.0 : 0;
    if (!steady) {
      against_since_.reset();
      pending_turn_.reset();
    } else if (!against_since_ ||
               angle_between(*heading, static_cast<float>(std::atan2(against_sin_, against_cos_) * 180.0 / kPi)) >
                   kSteadyDeg) {
      against_since_ = f.t;
      against_fixes_ = 1;
      against_sin_ = std::sin(rad);
      against_cos_ = std::cos(rad);
      pending_turn_.reset();
    } else {
      ++against_fixes_;
      against_sin_ += std::sin(rad);
      against_cos_ += std::cos(rad);
    }
    if (against_since_ && against_fixes_ >= kTurnFixes && f.t - *against_since_ >= kTurnMs) {
      const Match other = search(q, 0, xy_.size(), Hint{heading, std::nullopt, std::nullopt, expected});
      if (!may_switch(m, other, heading, false)) {
        pending_turn_.reset();
      } else if (pending_turn_ && std::abs(other.along_m - *pending_turn_) < kJumpAgreeM + travel) {
        switch_to(m, other);
        moved = true;
      } else {
        pending_turn_ = other.along_m;
      }
    }
  }

  const auto publish = [&](const Match& mm) {
    seg_ = mm.seg;
    s_.on_route_known = true;
    s_.along_m = mm.along_m;
    s_.off_m = mm.off_m;
    s_.remaining_m = std::max(0.0, c_.length_m() - mm.along_m);
    {
      const std::size_t i = mm.seg;
      const double seg = c_.pts[i + 1].dist_m - c_.pts[i].dist_m;
      const double t = seg > 0 ? (mm.along_m - c_.pts[i].dist_m) / seg : 0;
      const float done = ascent_at_[i] + static_cast<float>((ascent_at_[i + 1] - ascent_at_[i]) * t);
      s_.ascent_remaining_m = std::max(0.f, total_ascent_ - done);
    }
    s_.bearing_to_route_deg = bearing_deg(q, mm.at);
  };
  publish(m);

  // Off course, with hysteresis; the 5 s timer runs in tick().
  if (m.off_m > kOffRaiseM) {
    if (!far_since_) far_since_ = f.t;
  } else {
    far_since_.reset();
    if (m.off_m < kOffClearM && s_.off_course) {
      s_.off_course = false;
      // Rejoining anywhere is progress, not riding backwards, and is joining afresh.
      best_along_ = start_along_ = join_along_ = m.along_m;
      moved = true;
    }
  }

  // Wrong way, only while on the route.
  if (first) {
    best_along_ = min_along_ = start_along_ = join_along_ = m.along_m;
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
          // Riding steadily back 100 m. If another pass of this place runs the rider's way and
          // lies a little ahead (turned back short of an out-and-back's tip, or a turnaround
          // missed while the heading lagged), they are on that leg, not riding the wrong way.
          const Match other = search(q, 0, xy_.size(), Hint{heading, std::nullopt, std::nullopt, std::nullopt});
          if (heading && against(m, heading) && may_switch(m, other, heading, true)) {
            switch_to(m, other);
            publish(m);
            moved = true;
          } else {
            s_.wrong_way = true;
            min_along_ = m.along_m;
          }
          backwards_since_.reset();
        }
      } else {
        backwards_since_.reset();
      }
    }
  }

  // Progress actually ridden: the sum of signed steps along the route no longer than the
  // rider's own travel, so jitter while stopped cancels out. A move to another place on the
  // route is not riding.
  if (!first && !moved && !s_.off_course) {
    const double travel = last_q_ ? std::hypot(q.x - last_q_->x, q.y - last_q_->y) : 0;
    const double step = m.along_m - prev_along;
    if (std::abs(step) <= travel + kTieM) ridden_m_ = std::max(0.0, ridden_m_ + step);
  }
  // Joining a loop (or an out-and-back) just before its start is not finishing it: a quarter
  // of it must be ridden first, so one joined in its last quarter finishes only after going
  // round again. Joined anywhere else on a loop, it is finished after a lap, back where joined.
  const XY end = xy_.back();
  const double length = c_.length_m();
  const bool rode_enough = !loop_ || ridden_m_ >= 0.25 * length;
  const bool at_end = rode_enough && m.along_m >= 0.9 * length && std::hypot(q.x - end.x, q.y - end.y) < kFinishM;
  const bool lap = loop_ && ridden_m_ >= length - kJumpM && m.along_m >= join_along_ - kFinishM &&
                   m.along_m <= join_along_ + kJumpM;
  s_.finished = s_.finished || (!moved && (at_end || lap));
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
