#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace hog {

// When summer time applies. kUs: second Sunday of March 02:00 local to first Sunday of November
// 02:00 local. kEu: last Sunday of March to last Sunday of October, 01:00 UTC both.
enum class DstRule { kNone, kUs, kEu };

struct TimeZoneInfo {
  const char* id;     // IANA name, as stored in settings.json
  const char* label;  // shown on the device
  int std_offset_min;
  DstRule dst;
};

// The zones offered on the device, west to east.
std::span<const TimeZoneInfo> time_zones();
const TimeZoneInfo* find_time_zone(std::string_view id);

// Turns UTC into the rider's local time: a named zone (with its summer time) or, without one, a
// fixed offset from settings.json. Also knows whether the clock shows 24 or 12 hours.
class LocalTime {
 public:
  LocalTime() = default;
  // A fixed offset and the 24-hour clock (what settings.json gave before time zones).
  LocalTime(int fixed_offset_min) : fixed_offset_min_(fixed_offset_min) {}  // NOLINT: implicit on purpose

  void set_zone(const TimeZoneInfo* zone) { zone_ = zone; }
  const TimeZoneInfo* zone() const { return zone_; }
  void set_fixed_offset(int min) { fixed_offset_min_ = min; }
  void set_24h(bool on) { h24_ = on; }
  bool is_24h() const { return h24_; }

  int offset_min(std::int64_t utc_s) const;
  std::int64_t to_local(std::int64_t utc_s) const { return utc_s + offset_min(utc_s) * 60LL; }
  // "07:15" or "7:15 AM".
  std::string clock(std::int64_t utc_s) const;
  // The zone's label, or "UTC+2" / "UTC-4:30" for a fixed offset.
  std::string zone_label() const;

 private:
  const TimeZoneInfo* zone_ = nullptr;
  int fixed_offset_min_ = 0;
  bool h24_ = true;
};

// Whether summer time is on at `utc_s` in a zone with this standard offset and rule.
bool dst_active(DstRule rule, int std_offset_min, std::int64_t utc_s);

// Unix seconds of a UTC calendar date and time (no range checks).
std::int64_t unix_from_utc(int year, int month, int day, int hour, int minute, int second);

}  // namespace hog
