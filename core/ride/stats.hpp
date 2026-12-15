#pragma once

#include <cstdint>
#include <deque>
#include <optional>
#include <span>

namespace hog {

// Each add_second() call is one second of data. An empty value means the sensor was stale
// that second and is skipped entirely (neither zero nor counted). Ride totals only include
// seconds while recording; the short rolling averages also run before the ride starts so
// the rider can see live numbers at the start line, and start again after a dropout.
class PowerStats {
 public:
  void add_second(std::optional<int> watts, bool recording);
  // The ride-total part of add_second(watts, true), for a second first added with recording
  // false and found later to be moving time (see RideEngine and auto-pause).
  void add_recorded(int watts);

  std::optional<int> avg_3s() const { return rolling(3); }
  std::optional<int> avg_10s() const { return rolling(10); }
  std::optional<int> average() const;
  std::optional<int> maximum() const;
  std::optional<int> normalized() const;
  std::optional<float> intensity_factor(float ftp) const;
  std::optional<float> tss(float ftp) const;
  double kilojoules() const { return joules_ / 1000.0; }

 private:
  std::optional<int> rolling(std::size_t n) const;
  std::optional<double> normalized_exact() const;

  std::deque<int> recent_;       // last 10 samples since the last missing one, any state
  bool last_present_ = false;
  std::int64_t count_ = 0;       // present seconds while recording
  double sum_ = 0;
  double joules_ = 0;
  int max_ = 0;
  std::deque<int> np_window_;    // last 30 present recording samples
  double np_window_sum_ = 0;
  double np_sum4_ = 0;
  std::int64_t np_count_ = 0;
};

class HeartRateStats {
 public:
  void add_second(std::optional<int> bpm, bool recording);
  std::optional<int> average() const;
  std::optional<int> maximum() const;

 private:
  std::int64_t count_ = 0;
  double sum_ = 0;
  int max_ = 0;
};

class CadenceStats {
 public:
  void add_second(std::optional<float> rpm, bool recording);
  std::optional<int> average() const;

 private:
  std::int64_t count_ = 0;
  double sum_ = 0;
};

// 0-based training zone: the first i where value * 100 < reference * upper_pct[i];
// upper_pct.size() when above every bound.
int zone_index(int value, int reference, std::span<const int> upper_pct);

// Position of `value` on a zone gauge, 0 to 1. Each of the upper_pct.size() + 1 zones takes an
// equal share; within a zone the position is linear between its bounds. The first zone starts
// at `floor_pct` of the reference and the last ends at `top_pct`; values outside clamp to 0 or 1.
float zone_gauge(int value, int reference, std::span<const int> upper_pct, int floor_pct, int top_pct);

}  // namespace hog
