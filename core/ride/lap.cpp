#include "core/ride/lap.hpp"

#include <algorithm>
#include <cmath>

namespace hog {

void LapAccumulator::begin(Millis elapsed_ms, Millis moving_ms, double distance_m, float ascent_m,
                           float descent_m) {
  *this = LapAccumulator{};
  start_elapsed_ = elapsed_ms;
  start_moving_ = moving_ms;
  start_distance_ = distance_m;
  start_ascent_ = ascent_m;
  start_descent_ = descent_m;
}

void LapAccumulator::add_second(std::optional<float> speed_mps, std::optional<int> bpm,
                                std::optional<float> rpm, std::optional<int> watts) {
  if (speed_mps) max_speed_ = std::max(max_speed_.value_or(0.f), *speed_mps);
  if (bpm) {
    hr_sum_ += *bpm;
    ++hr_n_;
    max_hr_ = std::max(max_hr_, *bpm);
  }
  if (rpm) {
    cad_sum_ += *rpm;
    ++cad_n_;
  }
  if (watts) {
    const int w = std::max(0, *watts);
    power_sum_ += w;
    ++power_n_;
    max_power_ = std::max(max_power_, w);
  }
}

std::optional<int> LapAccumulator::avg(double sum, std::int64_t n) {
  if (n == 0) return std::nullopt;
  return static_cast<int>(std::lround(sum / static_cast<double>(n)));
}

std::optional<float> LapAccumulator::avg_speed_mps(Millis moving_ms, double total_m) const {
  const Millis t = timer_ms(moving_ms);
  if (t < 1000) return std::nullopt;
  return static_cast<float>(distance_m(total_m) / (static_cast<double>(t) / 1000.0));
}

LapSummary LapAccumulator::close(int index, Millis elapsed_ms, Millis moving_ms, double distance_m,
                                 float ascent_m, float descent_m, bool session_end) const {
  LapSummary l;
  l.index = index;
  l.start_elapsed_ms = start_elapsed_;
  l.elapsed_ms = elapsed_ms - start_elapsed_;
  l.timer_ms = timer_ms(moving_ms);
  l.distance_m = this->distance_m(distance_m);
  l.avg_speed_mps = avg_speed_mps(moving_ms, distance_m);
  l.max_speed_mps = max_speed_;
  l.avg_hr = avg(hr_sum_, hr_n_);
  if (hr_n_ > 0) l.max_hr = max_hr_;
  l.avg_cadence = avg(cad_sum_, cad_n_);
  l.avg_power = avg(power_sum_, power_n_);
  if (power_n_ > 0) l.max_power = max_power_;
  l.ascent_m = ascent_m - start_ascent_;
  l.descent_m = descent_m - start_descent_;
  l.session_end = session_end;
  return l;
}

}  // namespace hog
