#pragma once

#include <optional>
#include <vector>

#include "core/nav/course.hpp"
#include "core/nav/polyline.hpp"
#include "core/ride/inputs.hpp"

namespace hog {

struct RouteState {
  bool on_route_known = false;      // false until the first fix was matched
  double along_m = 0;               // distance along the route of the matched point
  double off_m = 0;                 // distance from the route
  double remaining_m = 0;
  float ascent_remaining_m = 0;     // 0 when the course has no elevation
  const Cue* next_cue = nullptr;    // first cue not yet 20 m behind
  double to_next_cue_m = 0;
  const Cue* cue_after = nullptr;   // the cue after next_cue, for "then"
  bool off_course = false;
  bool wrong_way = false;
  float bearing_to_route_deg = 0;   // absolute bearing from the rider to the nearest route point
  std::optional<float> heading_deg; // from the fix, else from the last 10 m of travel
  std::optional<LatLon> position;   // the last fix used
  bool finished = false;            // within 30 m of the end after 90% of the route (on a loop,
                                    // also after riding a quarter of it), or a whole lap of a
                                    // loop ridden back to where it was joined. A loop or an
                                    // out-and-back joined in its last quarter finishes only
                                    // after going round again.
};

// Follows the rider along a course. Where the route passes a place more than once, the pass
// where the rider can be by now is taken, then the one the rider faces (heading from the fix,
// else from the last 10 m of travel); on the first fix and after a GPS dropout the heading
// decides. A rider steadily facing against the matched pass for 5 s is moved to a pass that runs
// their way, if they joined less than 100 m ago (the return leg of an out-and-back), the pass
// is just beyond the furthest point reached (round the route's own turnaround), or a GPS
// dropout was long enough to get there. A rider who has ridden steadily back 100 m is also
// moved to such a pass up to 1 km ahead (turned back short of an out-and-back's tip).
// Otherwise turning round is riding the wrong way. Off course: more than 50 m from
// the route for 5 s, cleared within 30 m. Wrong way: distance along the route 100 m behind the
// best on three fixes in a row, cleared after 20 m forward.
// No fix for 3 s freezes the alerts.
class RouteTracker {
 public:
  explicit RouteTracker(Course c);

  void on_fix(const GnssFix& f);  // invalid fixes and hdop over 5 are ignored
  void tick(Millis now);
  const RouteState& state() const { return s_; }
  const Course& course() const { return c_; }

 private:
  struct Match {
    std::size_t seg = 0;
    double along_m = 0;
    double off_m = 1e18;
    XY at;
  };
  // How to choose between passes of the same place (out-and-back, crossings, a loop's start
  // and end), in order: a pass with its distance along in [window_lo, window_hi] (else the one
  // nearest it), then one whose
  // direction agrees with `heading_deg`, then the one nearest `expected_along` (or the earliest
  // when there is none).
  struct Hint {
    std::optional<float> heading_deg;
    std::optional<double> window_lo;
    std::optional<double> window_hi;
    std::optional<double> expected_along;
  };
  // Whether the rider, heading `heading_deg`, runs against the pass `m`. Near a vertex both
  // segments that meet there must run against, so a sharp corner is not taken for a turnaround.
  Match search(XY q, std::size_t lo, std::size_t hi, const Hint& hint) const;
  bool against(const Match& m, std::optional<float> heading_deg) const;
  Match match_at(XY q, std::size_t seg) const;
  // Whether the rider, matched to `m` but facing against it, may be moved to `other`.
  bool may_switch(const Match& m, const Match& other, std::optional<float> heading, bool backwards_100m) const;
  void switch_to(Match& m, const Match& other);
  void update_cues();

  Course c_;
  LocalFrame frame_;
  std::vector<XY> xy_;
  std::vector<float> ascent_at_;  // climbing done from the start to each point
  float total_ascent_ = 0;
  RouteState s_;

  std::size_t seg_ = 0;
  std::optional<Millis> last_fix_t_;
  std::optional<XY> last_q_;
  std::optional<XY> heading_from_;
  std::optional<Millis> heading_t_;  // when the heading was last set
  std::optional<Millis> far_since_;
  std::optional<Millis> last_full_t_;
  std::optional<Millis> against_since_;  // facing steadily against the matched pass since then
  int against_fixes_ = 0;
  double against_sin_ = 0;  // sums for the circular mean of the heading while against
  double against_cos_ = 0;
  std::optional<double> pending_turn_;   // along of a pass the rider faces, waiting for a second fix
  std::optional<double> pending_jump_;   // along of a far whole-route match waiting for a second fix
  std::optional<Millis> backwards_since_;
  double best_along_ = 0;
  double min_along_ = 0;
  bool loop_ = false;        // ends where it starts
  double start_along_ = 0;   // where the rider joined (or was moved to) the route
  double ridden_m_ = 0;      // net progress along the route, fix by fix
  double join_along_ = 0;    // where the rider joined the route, for finishing a lap of a loop
  std::optional<double> dropout_reach_m_;  // how far the rider could have gone in the last dropout
  double dropout_along_ = 0;               // where they were matched after it
};

}  // namespace hog
