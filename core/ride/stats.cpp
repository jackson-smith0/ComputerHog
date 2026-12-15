#include "core/ride/stats.hpp"

#include <algorithm>
#include <cmath>

namespace hog {
namespace {
constexpr std::size_t kNpWindow = 30;
constexpr std::size_t kRecentWindow = 10;
}  // namespace

void PowerStats::add_second(std::optional<int> watts, bool recording) {
  last_present_ = watts.has_value();
  if (!watts) {
    // After a dropout the 3 s and 10 s averages start again: power from before it is not
    // what the rider is doing now.
    recent_.clear();
    return;
  }
  const int w = std::max(0, *watts);
  recent_.push_back(w);
  if (recent_.size() > kRecentWindow) recent_.pop_front();
  if (recording) add_recorded(w);
}

void PowerStats::add_recorded(int watts) {
  const int w = std::max(0, watts);
  ++count_;
  sum_ += w;
  joules_ += w;
  max_ = std::max(max_, w);

  np_window_.push_back(w);
  np_window_sum_ += w;
  if (np_window_.size() > kNpWindow) {
    np_window_sum_ -= np_window_.front();
    np_window_.pop_front();
  }
  if (np_window_.size() == kNpWindow) {
    const double mean = np_window_sum_ / kNpWindow;
    np_sum4_ += mean * mean * mean * mean;
    ++np_count_;
  }
}

std::optional<int> PowerStats::rolling(std::size_t n) const {
  if (!last_present_ || recent_.empty()) return std::nullopt;
  const std::size_t take = std::min(n, recent_.size());
  double s = 0;
  for (std::size_t i = recent_.size() - take; i < recent_.size(); ++i) s += recent_[i];
  return static_cast<int>(std::lround(s / take));
}

std::optional<int> PowerStats::average() const {
  if (count_ == 0) return std::nullopt;
  return static_cast<int>(std::lround(sum_ / count_));
}

std::optional<int> PowerStats::maximum() const {
  if (count_ == 0) return std::nullopt;
  return max_;
}

std::optional<double> PowerStats::normalized_exact() const {
  if (np_count_ == 0) return std::nullopt;
  return std::pow(np_sum4_ / np_count_, 0.25);
}

std::optional<int> PowerStats::normalized() const {
  auto np = normalized_exact();
  if (!np) return std::nullopt;
  return static_cast<int>(std::lround(*np));
}

std::optional<float> PowerStats::intensity_factor(float ftp) const {
  auto np = normalized_exact();
  if (!np || ftp <= 0) return std::nullopt;
  return static_cast<float>(*np / ftp);
}

std::optional<float> PowerStats::tss(float ftp) const {
  auto np = normalized_exact();
  if (!np || ftp <= 0) return std::nullopt;
  const double intensity = *np / ftp;
  return static_cast<float>(count_ * *np * intensity / (ftp * 3600.0) * 100.0);
}

void HeartRateStats::add_second(std::optional<int> bpm, bool recording) {
  if (!bpm || !recording || *bpm <= 0) return;
  ++count_;
  sum_ += *bpm;
  max_ = std::max(max_, *bpm);
}

std::optional<int> HeartRateStats::average() const {
  if (count_ == 0) return std::nullopt;
  return static_cast<int>(std::lround(sum_ / count_));
}

std::optional<int> HeartRateStats::maximum() const {
  if (count_ == 0) return std::nullopt;
  return max_;
}

void CadenceStats::add_second(std::optional<float> rpm, bool recording) {
  if (!rpm || !recording || *rpm <= 0) return;
  ++count_;
  sum_ += *rpm;
}

std::optional<int> CadenceStats::average() const {
  if (count_ == 0) return std::nullopt;
  return static_cast<int>(std::lround(sum_ / count_));
}

int zone_index(int value, int reference, std::span<const int> upper_pct) {
  for (std::size_t i = 0; i < upper_pct.size(); ++i) {
    if (static_cast<std::int64_t>(value) * 100 < static_cast<std::int64_t>(reference) * upper_pct[i]) {
      return static_cast<int>(i);
    }
  }
  return static_cast<int>(upper_pct.size());
}

float zone_gauge(int value, int reference, std::span<const int> upper_pct, int floor_pct, int top_pct) {
  if (reference <= 0 || upper_pct.empty()) return 0.0f;
  const double pct = 100.0 * value / reference;
  const std::size_t zones = upper_pct.size() + 1;
  for (std::size_t i = 0; i < zones; ++i) {
    const double lo = i == 0 ? floor_pct : upper_pct[i - 1];
    const double hi = i + 1 == zones ? top_pct : upper_pct[i];
    if (pct < hi || i + 1 == zones) {
      double f = hi > lo ? (pct - lo) / (hi - lo) : 1.0;
      f = f < 0 ? 0 : (f > 1 ? 1 : f);
      if (i == 0 && pct < lo) f = 0;
      return static_cast<float>((static_cast<double>(i) + f) / static_cast<double>(zones));
    }
  }
  return 1.0f;
}

}  // namespace hog
