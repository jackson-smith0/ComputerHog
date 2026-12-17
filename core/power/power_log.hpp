#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

#include "core/util/time.hpp"
#include "hal/storage.hpp"

namespace hog {

// What the unit was doing at one moment, for working out battery life (Phase 7). One CSV line
// per sample; tools/power/battery_report.py reads the files.
struct BatterySample {
  Millis uptime_ms = 0;
  std::optional<std::int64_t> utc_s;
  std::optional<int> battery_mv;  // from the helper chip, once it has measured
  std::optional<int> battery_pct;
  int charge_status = -1;  // the helper chip's raw status byte, -1 before the first
  bool charging = false;
  const char* ride = "idle";  // idle, running, autopaused, paused or stopped
  bool screen_on = true;
  int brightness_pct = 0;
  int cpu_max_mhz = 0;  // the clock the CPU may run at
  int cpu_min_mhz = 0;  // the clock it drops to when idle (= max without scaling)
  bool gnss_fix = false;
  int sats = 0;
  bool wifi_on = false;
  int ble_links = 0;
  // Street map redraws since the previous sample and the time they took together.
  std::uint32_t map_redraws = 0;
  std::uint32_t map_busy_ms = 0;
  std::uint32_t free_internal_kb = 0;
  std::uint32_t min_free_internal_kb = 0;  // lowest since boot
  std::uint32_t free_psram_kb = 0;
};

std::string power_csv_header();
std::string power_csv_line(const BatterySample& s);

// power/power-NNNN.csv: one file per start of the unit, numbered on from the highest already
// there (the clock may not be known at boot), a line a minute. Only the newest kKeep files are
// kept, so the eMMC never fills with them (a file is about 120 bytes a minute).
class PowerLog {
 public:
  static constexpr const char* kDir = "power";
  static constexpr std::size_t kKeep = 40;
  static constexpr Millis kInterval = 60'000;

  explicit PowerLog(Storage& st) : st_(st) {}

  // Picks the file for this start, writes its header and removes the oldest files past kKeep.
  bool start();
  // Writes a line when kInterval has passed since the last one (the first sample is written at
  // once), or at once when `force` (the charger was plugged in or out, for example). Synced
  // to the eMMC each time so a flat battery loses at most the line being written.
  bool maybe_add(const BatterySample& s, bool force = false);
  const std::string& path() const { return path_; }
  std::size_t lines() const { return lines_; }

 private:
  Storage& st_;
  std::string path_;
  std::optional<Millis> last_;
  std::size_t lines_ = 0;
};

// The number in a power log name ("power-0042.csv" is 42), nothing for other names.
std::optional<int> power_log_number(const std::string& name);

}  // namespace hog
