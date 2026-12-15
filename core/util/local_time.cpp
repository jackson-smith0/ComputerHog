#include "core/util/local_time.hpp"

#include <array>
#include <cstdio>
#include <cstdlib>

#include "core/util/time.hpp"

namespace hog {
namespace {

constexpr std::array<TimeZoneInfo, 16> kZones{{
    {"Pacific/Honolulu", "Honolulu", -600, DstRule::kNone},
    {"America/Anchorage", "Anchorage", -540, DstRule::kUs},
    {"America/Los_Angeles", "Los Angeles", -480, DstRule::kUs},
    {"America/Phoenix", "Phoenix", -420, DstRule::kNone},
    {"America/Denver", "Denver", -420, DstRule::kUs},
    {"America/Chicago", "Chicago", -360, DstRule::kUs},
    {"America/New_York", "New York", -300, DstRule::kUs},
    {"America/Halifax", "Halifax", -240, DstRule::kUs},
    {"UTC", "UTC", 0, DstRule::kNone},
    {"Europe/London", "London", 0, DstRule::kEu},
    {"Europe/Paris", "Paris, Berlin", 60, DstRule::kEu},
    {"Europe/Athens", "Athens", 120, DstRule::kEu},
    {"Asia/Dubai", "Dubai", 240, DstRule::kNone},
    {"Asia/Kolkata", "India", 330, DstRule::kNone},
    {"Asia/Singapore", "Singapore", 480, DstRule::kNone},
    {"Asia/Tokyo", "Tokyo", 540, DstRule::kNone},
}};

constexpr std::int64_t days_from_civil(int year, int month, int day) {
  const std::int64_t y = year - (month <= 2 ? 1 : 0);
  const std::int64_t era = (y >= 0 ? y : y - 399) / 400;
  const std::int64_t yoe = y - era * 400;
  const std::int64_t mp = (month + 9) % 12;
  const std::int64_t doy = (153 * mp + 2) / 5 + day - 1;
  const std::int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + doe - 719468;
}

// 0 = Sunday.
constexpr int weekday(int year, int month, int day) {
  const std::int64_t d = days_from_civil(year, month, day);
  return static_cast<int>(((d % 7) + 11) % 7);
}

// Day of the month of the n-th (1-based) Sunday, or of the last one for n = 0.
int sunday(int year, int month, int n) {
  if (n > 0) {
    const int first = 1 + (7 - weekday(year, month, 1)) % 7;
    return first + 7 * (n - 1);
  }
  static constexpr int kDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  int last = kDays[month - 1];
  if (month == 2 && (year % 4 == 0 && (year % 100 != 0 || year % 400 == 0))) last = 29;
  return last - weekday(year, month, last);
}

}  // namespace

std::int64_t unix_from_utc(int year, int month, int day, int hour, int minute, int second) {
  return days_from_civil(year, month, day) * 86400 + hour * 3600 + minute * 60 + second;
}

std::span<const TimeZoneInfo> time_zones() { return kZones; }

const TimeZoneInfo* find_time_zone(std::string_view id) {
  for (const TimeZoneInfo& z : kZones) {
    if (id == z.id) return &z;
  }
  return nullptr;
}

bool dst_active(DstRule rule, int std_offset_min, std::int64_t utc_s) {
  if (rule == DstRule::kNone) return false;
  // The year as seen locally; summer time never starts or ends near New Year.
  const int year = civil_from_unix(utc_s + std_offset_min * 60LL).year;
  std::int64_t start = 0, end = 0;
  if (rule == DstRule::kUs) {
    // 02:00 standard time, and 02:00 summer time (01:00 standard).
    start = unix_from_utc(year, 3, sunday(year, 3, 2), 2, 0, 0) - std_offset_min * 60LL;
    end = unix_from_utc(year, 11, sunday(year, 11, 1), 1, 0, 0) - std_offset_min * 60LL;
  } else {
    start = unix_from_utc(year, 3, sunday(year, 3, 0), 1, 0, 0);
    end = unix_from_utc(year, 10, sunday(year, 10, 0), 1, 0, 0);
  }
  return utc_s >= start && utc_s < end;
}

int LocalTime::offset_min(std::int64_t utc_s) const {
  if (zone_ == nullptr) return fixed_offset_min_;
  return zone_->std_offset_min + (dst_active(zone_->dst, zone_->std_offset_min, utc_s) ? 60 : 0);
}

std::string LocalTime::clock(std::int64_t utc_s) const {
  const std::int64_t local = to_local(utc_s);
  const std::int64_t day_s = ((local % 86400) + 86400) % 86400;
  const int h = static_cast<int>(day_s / 3600);
  const int m = static_cast<int>(day_s / 60 % 60);
  char buf[16];
  if (h24_) {
    std::snprintf(buf, sizeof buf, "%02d:%02d", h, m);
  } else {
    std::snprintf(buf, sizeof buf, "%d:%02d %s", h % 12 == 0 ? 12 : h % 12, m, h < 12 ? "AM" : "PM");
  }
  return buf;
}

std::string LocalTime::zone_label() const {
  if (zone_ != nullptr) return zone_->label;
  const int a = std::abs(fixed_offset_min_);
  char buf[16];
  if (a % 60 == 0) {
    std::snprintf(buf, sizeof buf, "UTC%c%d", fixed_offset_min_ < 0 ? '-' : '+', a / 60);
  } else {
    std::snprintf(buf, sizeof buf, "UTC%c%d:%02d", fixed_offset_min_ < 0 ? '-' : '+', a / 60, a % 60);
  }
  if (fixed_offset_min_ == 0) return "UTC";
  return buf;
}

}  // namespace hog
