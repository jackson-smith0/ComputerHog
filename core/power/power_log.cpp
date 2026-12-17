#include "core/power/power_log.hpp"

#include <algorithm>
#include <cstdio>
#include <span>
#include <vector>

namespace hog {

namespace {

std::span<const std::uint8_t> bytes(const std::string& s) {
  return {reinterpret_cast<const std::uint8_t*>(s.data()), s.size()};
}

template <typename T>
std::string opt(const std::optional<T>& v) {
  return v ? std::to_string(*v) : std::string();
}

}  // namespace

std::string power_csv_header() {
  return "uptime_s,utc_s,battery_mv,battery_pct,charge_status,charging,ride,screen_on,brightness_"
         "pct,"
         "cpu_max_mhz,cpu_min_mhz,gnss_fix,sats,wifi_on,ble_links,map_redraws,map_busy_ms,"
         "free_internal_kb,min_free_internal_kb,free_psram_kb\n";
}

std::string power_csv_line(const BatterySample& s) {
  std::string out;
  out.reserve(128);
  auto field = [&out](const std::string& v) {
    if (!out.empty()) out += ',';
    out += v;
  };
  field(std::to_string(s.uptime_ms / 1000));
  field(opt(s.utc_s));
  field(opt(s.battery_mv));
  field(opt(s.battery_pct));
  field(s.charge_status >= 0 ? std::to_string(s.charge_status) : std::string());
  field(s.charging ? "1" : "0");
  field(s.ride != nullptr ? s.ride : "");
  field(s.screen_on ? "1" : "0");
  field(std::to_string(s.brightness_pct));
  field(std::to_string(s.cpu_max_mhz));
  field(std::to_string(s.cpu_min_mhz));
  field(s.gnss_fix ? "1" : "0");
  field(std::to_string(s.sats));
  field(s.wifi_on ? "1" : "0");
  field(std::to_string(s.ble_links));
  field(std::to_string(s.map_redraws));
  field(std::to_string(s.map_busy_ms));
  field(std::to_string(s.free_internal_kb));
  field(std::to_string(s.min_free_internal_kb));
  field(std::to_string(s.free_psram_kb));
  out += '\n';
  return out;
}

std::optional<int> power_log_number(const std::string& name) {
  constexpr std::string_view kPrefix = "power-";
  constexpr std::string_view kSuffix = ".csv";
  if (name.size() <= kPrefix.size() + kSuffix.size() || !name.starts_with(kPrefix) ||
      !name.ends_with(kSuffix)) {
    return std::nullopt;
  }
  const std::string digits =
      name.substr(kPrefix.size(), name.size() - kPrefix.size() - kSuffix.size());
  if (digits.size() > 6) return std::nullopt;
  int n = 0;
  for (const char c : digits) {
    if (c < '0' || c > '9') return std::nullopt;
    n = n * 10 + (c - '0');
  }
  return n;
}

bool PowerLog::start() {
  std::vector<std::pair<int, std::string>> logs;
  for (const std::string& name : st_.list(kDir)) {
    if (const auto n = power_log_number(name)) logs.emplace_back(*n, name);
  }
  std::sort(logs.begin(), logs.end());
  const int next = logs.empty() ? 1 : logs.back().first + 1;
  // Keep kKeep files counting the new one.
  while (logs.size() >= kKeep) {
    st_.remove(std::string(kDir) + "/" + logs.front().second);
    logs.erase(logs.begin());
  }
  char name[32];
  std::snprintf(name, sizeof name, "power-%04d.csv", next);
  path_ = std::string(kDir) + "/" + name;
  last_.reset();
  lines_ = 0;
  return st_.append(path_, bytes(power_csv_header())) && st_.sync(path_);
}

bool PowerLog::maybe_add(const BatterySample& s, bool force) {
  if (path_.empty()) return false;
  if (!force && last_ && s.uptime_ms - *last_ < kInterval) return false;
  last_ = s.uptime_ms;
  const bool ok = st_.append(path_, bytes(power_csv_line(s))) && st_.sync(path_);
  if (ok) ++lines_;
  return ok;
}

}  // namespace hog
