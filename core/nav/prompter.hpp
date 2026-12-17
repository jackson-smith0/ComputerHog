#pragma once

#include <optional>
#include <string>

#include "core/nav/course.hpp"
#include "core/ride/snapshot.hpp"

namespace hog {

// kLeadIn is not raised by the Prompter: the app shows it while leading the rider to a route
// (to its start, or to its nearest point), with `note` saying which.
enum class NavAlert { kNone, kTurn, kOffCourse, kWrongWay, kBackOnCourse, kFinished, kLeadIn };

// What the floating navigation banner shows.
struct NavPrompt {
  NavAlert alert = NavAlert::kNone;
  CueKind kind = CueKind::kGeneric;  // for kTurn
  double distance_m = 0;             // to the turn, or from the route when off course
  std::string note;
  std::optional<CueKind> then_kind;  // the following turn when it is within 100 m
  float pointer_deg = 0;             // direction back to the route (or the lead-in target),
                                     // relative to the heading
};

// Decides from successive snapshots what the banner shows and when to beep. A turn shows
// from 250 m before it until the tracker moves on (20 m after it), with one beep about 15 s
// before it (100 to 400 m, and the banner shows from then if that is further out) and two
// about 4 s before it (20 to 60 m); without a speed, at 250 m and 30 m. Each sounds once per turn: cues come in route order, so a cue at or before one that
// already beeped stays quiet when GPS jitter swaps the next cue back (until the rider goes off
// course or the wrong way, or the route position moves back more than 100 m, so cues ridden
// again beep again). Off course and wrong way beep twice when raised and win
// over turns. "Back on course" shows for 3 s, the finish for 5 s with one beep.
class Prompter {
 public:
  // Returns how many beeps to sound now (0, 1 or 2).
  int update(const RideSnapshot& s, Millis now);
  const NavPrompt& prompt() const { return p_; }
  // Forgets everything, for a new route.
  void reset() { *this = Prompter{}; }

 private:
  NavPrompt p_;
  bool was_off_ = false;
  bool was_wrong_ = false;
  bool was_finished_ = false;
  std::optional<Millis> back_until_;
  std::optional<Millis> finish_until_;
  std::optional<double> beeped_far_;   // route distance of the furthest cue that had its 250 m beep
  std::optional<double> beeped_near_;  // ... and its 30 m beeps
  std::optional<double> last_along_;
};

}  // namespace hog
