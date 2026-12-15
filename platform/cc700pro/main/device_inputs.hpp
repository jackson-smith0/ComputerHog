#pragma once

// Turns what the CC700 Pro's drivers report (helper chip frames, key events, NMEA fixes) into the
// inputs the ride engine and the app take. No ESP-IDF headers here, so it is unit tested on the
// host (tests/test_cc700pro_inputs.cpp).

#include <cstdint>
#include <optional>
#include <span>

#include "core/ride/inputs.hpp"
#include "core/util/time.hpp"
#include "hal/input.hpp"

namespace hog::cc700 {

// One frame from the helper chip (the nRF), after the link checked its sync byte and CRC.
// Layout: A5, N, 6F, dir, type, cmd, payload..., CRC16 (see board/board.h).
struct HelperFrame {
  enum class Kind { kOther, kKey, kBattery, kBaro, kRtc, kPowerAck, kChargeStatus };
  Kind kind = Kind::kOther;
  int key = 0;          // kKey: 0, 1 or 2
  int key_event = 0;    // kKey: 1 click, 4 long press (repeats while held), 5 release after long
  int battery_pct = 0;  // kBattery: 0 to 100
  int battery_mv = 0;
  // kChargeStatus: the status byte of the 10 F0 02 frame the helper chip sends every 300 ms.
  // c606-oss saw 0 on battery and thinks it is the charger state; anything else is taken as
  // a charger being connected until the device shows otherwise.
  int charge_status = 0;
  float temp_c = 0;     // kBaro
  float pressure_pa = 0;
  // kRtc: the helper chip's clock, UTC. rtc_raw holds the six ss mm hh dd MM yy bytes as
  // sent; rtc_unix_s is only meaningful when rtc_valid (a never-set RTC can read day 0).
  bool rtc_valid = false;
  std::int64_t rtc_unix_s = 0;
  std::uint8_t rtc_raw[6] = {};
};

HelperFrame decode_helper_frame(std::span<const std::uint8_t> frame);

// Key events as the helper chip sends them. Unlike the simulator's key edges, the chip already
// tells click from long press, so this only maps keys and drops the repeats of a held key.
// Key 0 is Power, 1 Lap, 2 Start (c606-oss key roles for this board; to confirm on the device).
class KeyTranslator {
 public:
  // Holding Power this long past the first long-press event asks to switch off.
  static constexpr Millis kPowerOffHoldMs = 4000;

  std::optional<ButtonEvent> on_event(int key, int event, Millis now);
  // True once per hold when Power has been held long enough to switch off.
  bool take_power_off(Millis now);

 private:
  bool long_sent_[3] = {false, false, false};
  std::optional<Millis> power_long_since_;
  bool power_off_sent_ = false;
};

// The fields of the GNSS driver's state that the ride engine needs (mirrors gps_fix_t).
struct NmeaState {
  bool valid = false;
  int fix_quality = 0;
  int sats_used = 0;
  float hdop = 99.f;
  double lat = 0, lon = 0;
  float alt_m = 0;
  float speed_kmh = 0;
  float course_deg = 0;
  int hh = 0, mm = 0, ss = 0;
  int day = 0, mon = 0, year2 = 0;  // year2 = two digits, 2000 based
};

GnssFix to_gnss_fix(const NmeaState& s, Millis now);

// Wall clock for ride files: GPS time once there is any, the helper chip's clock before that.
class WallClock {
 public:
  void set_from_gps(std::int64_t unix_s, Millis now) { gps_ = Ref{unix_s, now}; }
  void set_from_rtc(std::int64_t unix_s, Millis now) { rtc_ = Ref{unix_s, now}; }
  std::optional<std::int64_t> now(Millis now) const;

 private:
  struct Ref {
    std::int64_t unix_s;
    Millis at;
  };
  std::optional<Ref> gps_;
  std::optional<Ref> rtc_;
};

// An RTC that was never set (a never-activated unit) reads some date in 2000 or so. Times
// before 2026-01-01 or from 2100 on (a corrupted frame) are not shown; GNSS time replaces
// the RTC as soon as there is a fix.
constexpr std::int64_t kEarliestPlausibleUtc = 1'767'225'600;  // 2026-01-01
constexpr std::int64_t kLatestPlausibleUtc = 4'102'444'800;    // 2100-01-01, excluded
inline bool rtc_plausible(std::int64_t unix_s) {
  return unix_s >= kEarliestPlausibleUtc && unix_s < kLatestPlausibleUtc;
}

// Unix seconds for a UTC calendar date and time (no range checks beyond the obvious).
std::optional<std::int64_t> unix_from_civil(int year, int month, int day, int hour, int minute,
                                            int second);

}  // namespace hog::cc700
