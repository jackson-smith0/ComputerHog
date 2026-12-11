#include "core/replay/replay.hpp"

#include <cmath>
#include <utility>

namespace hog {

Replay::Replay(std::vector<TrackPoint> points) : points_(std::move(points)) {}

Millis Replay::offset_ms(std::size_t i) const {
  return static_cast<Millis>(std::llround((points_[i].utc_s - points_.front().utc_s) * 1000.0));
}

Millis Replay::duration_ms() const { return points_.empty() ? 0 : offset_ms(points_.size() - 1); }

void Replay::advance_to(Millis now, RideEngine& engine) {
  while (next_ < points_.size() && offset_ms(next_) <= now) {
    const TrackPoint& p = points_[next_];
    const Millis t = offset_ms(next_);

    GnssFix fix;
    fix.t = t;
    fix.valid = true;
    fix.pos = p.pos;
    fix.alt_m = p.ele_m;
    fix.hdop = 0.8f;
    fix.sats = 12;
    fix.utc_s = static_cast<std::int64_t>(std::floor(p.utc_s));
    if (next_ > 0) {
      const TrackPoint& prev = points_[next_ - 1];
      const double dt = p.utc_s - prev.utc_s;
      if (dt > 0) {
        fix.speed_mps = static_cast<float>(haversine_m(prev.pos, p.pos) / dt);
        fix.course_deg = static_cast<float>(initial_bearing_deg(prev.pos, p.pos));
      }
    }
    engine.on_gnss(fix);

    if (p.hr) engine.on_heart_rate(HeartRateSample{t, *p.hr});
    if (p.power) {
      PowerSample ps{t, *p.power, std::nullopt};
      if (p.cad) ps.cadence_rpm = static_cast<float>(*p.cad);
      engine.on_power(ps);
    } else if (p.cad) {
      engine.on_cadence(CadenceSample{t, static_cast<float>(*p.cad)});
    }
    ++next_;
  }
}

}  // namespace hog
