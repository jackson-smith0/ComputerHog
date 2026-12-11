#pragma once

#include <vector>

#include "core/nav/climbs.hpp"
#include "core/nav/route_tracker.hpp"
#include "core/ride/snapshot.hpp"

namespace hog {

// A route being followed: the tracker plus the route's climbs.
class Navigator {
 public:
  explicit Navigator(Course c);

  void on_fix(const GnssFix& f) { tracker_.on_fix(f); }
  void tick(Millis now) { tracker_.tick(now); }
  // Copies the navigation results into the snapshot. Uses its utc_s and avg_speed_mps for the
  // arrival time, so call it after those are set.
  void fill(RideSnapshot& s) const;

  const RouteTracker& tracker() const { return tracker_; }
  const Course& course() const { return tracker_.course(); }
  const std::vector<Climb>& climbs() const { return climbs_; }
  // The climb the rider is on, else the next one; nullptr after the last.
  const Climb* current_or_next_climb() const;

 private:
  RouteTracker tracker_;
  std::vector<Climb> climbs_;
};

}  // namespace hog
