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
                                    // also after riding a quarter of it)
};

// Follows the rider along a course. Where the route passes a place more than once, the pass the
// rider faces is taken (heading from the fix, else from the last 10 m of travel), also on the
// first fix and after a GPS dropout. Off course: more than 50 m from the route for 5 s, cleared
// within 30 m. Wrong way: distance along the route 100 m behind the best on three fixes in a
// row, cleared after 20 m forward.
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
  // and end), in order: the pass whose direction agrees with `heading_deg`, then one with its
  // distance along in [window_lo, window_hi], then the one nearest `expected_along` (or the
  // earliest when there is none).
  struct Hint {
    std::optional<float> heading_deg;
    std::optional<double> window_lo;
    std::optional<double> window_hi;
    std::optional<double> expected_along;
  };
  Match search(XY q, std::size_t lo, std::size_t hi, const Hint& hint) const;
  bool against(const Match& m, std::optional<float> heading_deg) const;
  Match match_at(XY q, std::size_t seg) const;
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
  std::optional<Millis> far_since_;
  std::optional<Millis> last_full_t_;
  std::optional<Millis> last_turn_check_t_;  // last whole-route look for a pass the rider faces
  std::optional<double> pending_jump_;   // along of a far whole-route match waiting for a second fix
  std::optional<Millis> backwards_since_;
  double best_along_ = 0;
  double min_along_ = 0;
  bool loop_ = false;        // ends where it starts
  double start_along_ = 0;   // where the rider joined (or was moved to) the route
};

}  // namespace hog
