#pragma once

#include <cstddef>
#include <vector>

#include "core/io/gpx.hpp"
#include "core/ride/ride_engine.hpp"
#include "core/util/time.hpp"

namespace hog {

// Plays a recorded track into a RideEngine as if GNSS and sensors were live.
// Replay time 0 is the first point.
class Replay {
 public:
  explicit Replay(std::vector<TrackPoint> points);

  // Emits every point whose time is at or before `now`.
  void advance_to(Millis now, RideEngine& engine);
  bool finished() const { return next_ >= points_.size(); }
  Millis duration_ms() const;

 private:
  Millis offset_ms(std::size_t i) const;

  std::vector<TrackPoint> points_;
  std::size_t next_ = 0;
};

}  // namespace hog
