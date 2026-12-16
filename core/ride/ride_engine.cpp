#include "core/ride/ride_engine.hpp"

namespace hog {

RideEngine::RideEngine(UserProfile profile) : profile_(profile), timer_(profile.auto_pause) {}

void RideEngine::on_gnss(const GnssFix& fix) {
  if (fix.valid) {
    last_fix_ = fix;
    if (fix.utc_s) last_utc_fix_ = fix;
  }
  elevation_.on_gnss(fix);
  distance_.on_gnss(fix, timer_.is_recording());
  if (nav_ && fix.valid) nav_->on_fix(fix);
  if (fix.valid) follow_free(fix);
}

void RideEngine::follow_free(const GnssFix& fix) {
  // Where the rider is and which way they go, for the map without a route: the receiver's
  // course when moving, else the direction of the last 10 m.
  free_pos_ = fix.pos;
  if (fix.course_deg && fix.speed_mps.value_or(0) > 1.f) {
    free_heading_ = fix.course_deg;
    heading_from_ = fix.pos;
  } else if (!heading_from_) {
    heading_from_ = fix.pos;
  } else if (haversine_m(*heading_from_, fix.pos) >= 10.0) {
    free_heading_ = static_cast<float>(initial_bearing_deg(*heading_from_, fix.pos));
    heading_from_ = fix.pos;
  }
}

void RideEngine::set_route(std::optional<Course> c) {
  nav_ = c ? std::make_unique<Navigator>(std::move(*c)) : nullptr;
}

void RideEngine::on_baro(const BaroSample& s) {
  last_baro_ = s;
  elevation_.on_baro(s);
}

void RideEngine::on_heart_rate(const HeartRateSample& s) {
  // Straps without skin contact often send 0: treat it as no reading, so HR goes to -- after 3 s.
  if (s.bpm <= 0) return;
  last_hr_ = s;
}
void RideEngine::on_power(const PowerSample& s) { last_power_ = s; }
void RideEngine::on_cadence(const CadenceSample& s) { last_cadence_ = s; }

void RideEngine::on_speed(const SpeedSample& s) {
  last_speed_ = s;
  distance_.on_wheel(s, timer_.is_recording());
}

void RideEngine::start(Millis now) {
  timer_.start(now);
  lap_.begin(timer_.elapsed_ms(now), timer_.moving_ms(now), distance_.distance_m(),
             elevation_.ascent_m(), elevation_.descent_m());
  rebuild(now);
}
void RideEngine::commit_held() {
  for (const HeldSecond& h : held_) {
    if (h.watts) power_.add_recorded(*h.watts);
    hr_.add_second(h.bpm, true);
    cadence_.add_second(h.rpm, true);
    lap_.add_second(h.speed_mps, h.bpm, h.rpm, h.watts);
  }
  held_.clear();
}

void RideEngine::pause(Millis now) {
  // A manual pause is not backdated: the held seconds were moving time.
  commit_held();
  timer_.pause(now);
  rebuild(now);
}
void RideEngine::resume(Millis now) {
  timer_.resume(now);
  rebuild(now);
}
void RideEngine::stop(Millis now) {
  const bool in_ride = timer_.state() != RideTimer::State::kIdle &&
                       timer_.state() != RideTimer::State::kStopped;
  commit_held();
  timer_.stop(now);
  if (in_ride) close_lap(now, true);
  rebuild(now);
}

void RideEngine::lap(Millis now) {
  const auto st = timer_.state();
  if (st == RideTimer::State::kIdle || st == RideTimer::State::kStopped) return;
  commit_held();
  close_lap(now, false);
  lap_.begin(timer_.elapsed_ms(now), timer_.moving_ms(now), distance_.distance_m(),
             elevation_.ascent_m(), elevation_.descent_m());
  rebuild(now);
}

void RideEngine::close_lap(Millis now, bool session_end) {
  laps_.push_back(lap_.close(static_cast<int>(laps_.size()), timer_.elapsed_ms(now),
                             timer_.moving_ms(now), distance_.distance_m(), elevation_.ascent_m(),
                             elevation_.descent_m(), session_end));
}

LapSummary RideEngine::current_lap() const {
  return lap_.close(static_cast<int>(laps_.size()), snap_.elapsed_ms, snap_.moving_ms,
                    snap_.distance_m, snap_.ascent_m, snap_.descent_m, true);
}

void RideEngine::reset() {
  RideEngine fresh_engine{profile_};
  fresh_engine.last_fix_ = last_fix_;
  fresh_engine.last_utc_fix_ = last_utc_fix_;
  fresh_engine.last_baro_ = last_baro_;
  fresh_engine.last_hr_ = last_hr_;
  fresh_engine.last_power_ = last_power_;
  fresh_engine.last_speed_ = last_speed_;
  fresh_engine.last_cadence_ = last_cadence_;
  fresh_engine.battery_pct_ = battery_pct_;
  fresh_engine.charging_ = charging_;
  fresh_engine.clock_ref_ = clock_ref_;
  fresh_engine.clock_adjust_s_ = clock_adjust_s_;
  fresh_engine.gps_time_ = gps_time_;
  // Where the rider is and faces is not part of the ride: the map keeps it.
  fresh_engine.free_pos_ = free_pos_;
  fresh_engine.heading_from_ = heading_from_;
  fresh_engine.free_heading_ = free_heading_;
  fresh_engine.snap_ = RideSnapshot{};
  // The route stays loaded, but the next ride starts it afresh: progress, finished and the
  // distance ridden belong to the ride that ended.
  if (nav_) fresh_engine.nav_ = std::make_unique<Navigator>(nav_->course());
  *this = std::move(fresh_engine);
}

void RideEngine::tick(Millis now) {
  timer_.update(now, distance_.speed_mps(now));
  lap_.clamp_start(timer_.moving_ms(now));
  if (!held_.empty() && !timer_.slowing()) {
    if (timer_.is_recording()) {
      commit_held();  // sped up again before the delay ran out
    } else {
      held_.clear();  // auto-paused: moving time was backdated over them
    }
  }
  const bool slowing = timer_.slowing();
  const bool rec = timer_.is_recording() && !slowing;

  std::optional<int> watts;
  if (fresh(last_power_, now)) watts = last_power_->watts;
  std::optional<int> bpm;
  if (fresh(last_hr_, now)) bpm = last_hr_->bpm;
  std::optional<float> rpm;
  if (fresh(last_cadence_, now)) {
    rpm = last_cadence_->rpm;
  } else if (fresh(last_power_, now) && last_power_->cadence_rpm) {
    rpm = last_power_->cadence_rpm;
  }

  power_.add_second(watts, rec);  // live averages either way
  hr_.add_second(bpm, rec);
  cadence_.add_second(rpm, rec);
  elevation_.on_distance(distance_.distance_m(), timer_.is_recording());
  if (rec) lap_.add_second(distance_.speed_mps(now), bpm, rpm, watts);
  if (slowing) held_.push_back({watts, bpm, rpm, distance_.speed_mps(now)});
  if (nav_) nav_->tick(now);
  rebuild(now);
}

void RideEngine::rebuild(Millis now) {
  RideSnapshot s;
  s.state = timer_.state();
  s.elapsed_ms = timer_.elapsed_ms(now);
  s.moving_ms = timer_.moving_ms(now);

  s.speed_mps = distance_.speed_mps(now);
  s.distance_m = distance_.distance_m();
  if (s.moving_ms >= 1000) {
    s.avg_speed_mps = static_cast<float>(s.distance_m / (s.moving_ms / 1000.0));
  }
  if (s.state != RideTimer::State::kIdle) s.max_speed_mps = distance_.max_speed_mps();

  s.altitude_m = elevation_.altitude_m();
  s.grade_pct = elevation_.grade_pct();
  s.ascent_m = elevation_.ascent_m();
  s.descent_m = elevation_.descent_m();

  s.hr_connected = fresh(last_hr_, now);
  if (s.hr_connected) {
    s.heart_rate = last_hr_->bpm;
    s.hr_zone = zone_index(last_hr_->bpm, profile_.max_hr, profile_.hr_zone_upper_pct);
    s.hr_gauge = zone_gauge(last_hr_->bpm, profile_.max_hr, profile_.hr_zone_upper_pct, 50, 100);
  }
  s.avg_heart_rate = hr_.average();
  s.max_heart_rate = hr_.maximum();

  s.power_connected = fresh(last_power_, now);
  if (s.power_connected) s.power_instant = last_power_->watts < 0 ? 0 : last_power_->watts;
  s.power_3s = power_.avg_3s();
  s.power_10s = power_.avg_10s();
  const auto power_zone = [this](const std::optional<int>& w) -> std::optional<int> {
    if (!w) return std::nullopt;
    return zone_index(*w, static_cast<int>(profile_.ftp_w), profile_.power_zone_upper_pct);
  };
  s.power_zone = power_zone(s.power_3s);
  s.power_10s_zone = power_zone(s.power_10s);
  s.power_instant_zone = power_zone(s.power_instant);
  s.avg_power = power_.average();
  s.max_power = power_.maximum();
  s.normalized_power = power_.normalized();
  s.intensity_factor = power_.intensity_factor(profile_.ftp_w);
  s.tss = power_.tss(profile_.ftp_w);
  s.kilojoules = power_.kilojoules();

  s.cadence_connected = fresh(last_cadence_, now);
  if (s.cadence_connected) {
    s.cadence_rpm = last_cadence_->rpm;
  } else if (s.power_connected && last_power_->cadence_rpm) {
    s.cadence_rpm = last_power_->cadence_rpm;
  }
  s.avg_cadence = cadence_.average();
  if (fresh(last_baro_, now) && last_baro_->temp_c) s.temperature_c = last_baro_->temp_c;

  s.speed_connected = fresh(last_speed_, now);
  s.gps_fix = fresh(last_fix_, now);
  if (last_utc_fix_) {
    const Millis since = now - last_utc_fix_->t;
    s.gps_utc_s = *last_utc_fix_->utc_s + (since >= 0 ? since / 1000 : 0);
  }
  if (clock_ref_) {
    const Millis since = now - clock_ref_->at;
    s.unit_utc_s = clock_ref_->utc_s + (since >= 0 ? since / 1000 : 0);
  }
  if (gps_time_ && s.gps_utc_s) {
    s.utc_s = s.gps_utc_s;
  } else if (s.unit_utc_s) {
    s.utc_s = *s.unit_utc_s + clock_adjust_s_;
  } else if (s.gps_utc_s) {
    s.utc_s = *s.gps_utc_s + clock_adjust_s_;
  }
  s.battery_pct = battery_pct_;
  s.charging = charging_;

  if (s.state != RideTimer::State::kIdle) {
    const bool open = s.state != RideTimer::State::kStopped;
    s.lap_number = static_cast<int>(laps_.size()) + (open ? 1 : 0);
    if (open) {
      s.lap_ms = lap_.timer_ms(s.moving_ms);
      s.lap_distance_m = lap_.distance_m(s.distance_m);
      s.lap_avg_speed_mps = lap_.avg_speed_mps(s.moving_ms, s.distance_m);
      s.lap_avg_power = lap_.avg_power();
      s.lap_avg_heart_rate = lap_.avg_hr();
    }
    const std::size_t closed = open ? laps_.size() : (laps_.empty() ? 0 : laps_.size() - 1);
    if (closed > 0) s.last_lap_ms = laps_[closed - 1].timer_ms;
  }
  if (nav_) {
    nav_->fill(s);
  } else {
    s.rider_pos = free_pos_;
    s.heading_deg = free_heading_;
  }
  snap_ = s;
}

}  // namespace hog
