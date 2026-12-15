#include "platform/cc700pro/main/device_inputs.hpp"

namespace hog::cc700 {

namespace {

constexpr std::uint8_t kCmdSys = 0x10;
constexpr std::size_t kHeader = 6;  // A5, N, 6F, dir, type, cmd
constexpr std::size_t kCrc = 2;

std::uint16_t u16(const std::uint8_t* p) { return static_cast<std::uint16_t>(p[0] | (p[1] << 8)); }

std::uint32_t u32(const std::uint8_t* p) {
  return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
         (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

std::optional<Key> key_for(int index) {
  switch (index) {
    case 0: return Key::kPower;
    case 1: return Key::kLap;
    case 2: return Key::kStart;
    default: return std::nullopt;
  }
}

}  // namespace

HelperFrame decode_helper_frame(std::span<const std::uint8_t> f) {
  HelperFrame out;
  if (f.size() < kHeader + 1 + kCrc) return out;
  const std::uint8_t cmd = f[5];
  const std::uint8_t* p = f.data() + kHeader;
  const std::size_t n = f.size() - kHeader - kCrc;

  if (cmd == kCmdSys && p[0] == 0x49 && n >= 7) {
    out.kind = HelperFrame::Kind::kKey;
    out.key = p[1];
    out.key_event = p[6];
  } else if (cmd == kCmdSys && p[0] == 0xF0 && n >= 3 && p[1] == 0x02) {
    out.kind = HelperFrame::Kind::kChargeStatus;
    out.charge_status = p[2];
  } else if (cmd == kCmdSys && p[0] == 0xE2 && n >= 2 && p[1] == 0x02) {
    out.kind = HelperFrame::Kind::kPowerAck;
  } else if (cmd == 0x00 && p[0] == 0x52 && n >= 7) {
    if (p[6] > 100) return out;  // 0xFF: not measured yet
    out.kind = HelperFrame::Kind::kBattery;
    out.battery_mv = u16(p + 4);
    out.battery_pct = p[6];
  } else if (cmd == 0x00 && p[0] == 0x53 && n >= 8) {
    // ss mm hh dd MM yy: the day shares its byte with other bits, the month counts from 0
    // and the year from 1900.
    out.kind = HelperFrame::Kind::kRtc;
    for (int i = 0; i < 6; ++i) out.rtc_raw[i] = p[2 + i];
    const auto t = unix_from_civil(1900 + p[7], p[6] + 1, p[5] & 0x1F, p[4], p[3], p[2]);
    out.rtc_valid = t.has_value();
    out.rtc_unix_s = t.value_or(0);
  } else if (cmd == kCmdSys && p[0] == 0xF1 && n >= 8 && p[1] == 0x03) {
    const auto raw_temp = static_cast<std::int16_t>(u16(p + 2));
    const std::uint32_t raw_pressure = u32(p + 4);  // 0.01 Pa
    if (raw_pressure == 0) return out;
    out.kind = HelperFrame::Kind::kBaro;
    out.temp_c = static_cast<float>(raw_temp) / 100.f;
    out.pressure_pa = static_cast<float>(raw_pressure) / 100.f;
  }
  return out;
}

std::optional<ButtonEvent> KeyTranslator::on_event(int key, int event, Millis now) {
  const auto k = key_for(key);
  if (!k) return std::nullopt;
  const auto i = static_cast<std::size_t>(key);
  switch (event) {
    case 1:  // click, sent on release
      long_sent_[i] = false;
      if (*k == Key::kPower) power_long_since_.reset();
      return ButtonEvent{*k, Press::kShort};
    case 4:  // long press, repeated every ~250 ms while held
      if (long_sent_[i]) return std::nullopt;
      long_sent_[i] = true;
      if (*k == Key::kPower) {
        power_long_since_ = now;
        power_off_sent_ = false;
      }
      return ButtonEvent{*k, Press::kLong};
    case 5:  // release after a long press
      long_sent_[i] = false;
      if (*k == Key::kPower) power_long_since_.reset();
      return std::nullopt;
    default:
      return std::nullopt;
  }
}

bool KeyTranslator::take_power_off(Millis now) {
  if (!power_long_since_ || power_off_sent_) return false;
  if (now - *power_long_since_ < kPowerOffHoldMs) return false;
  power_off_sent_ = true;
  return true;
}

GnssFix to_gnss_fix(const NmeaState& s, Millis now) {
  GnssFix fix;
  fix.t = now;
  fix.valid = s.valid;
  fix.hdop = s.hdop;
  fix.sats = s.sats_used;
  if (s.year2 > 0 && s.mon > 0 && s.day > 0) {
    fix.utc_s = unix_from_civil(2000 + s.year2, s.mon, s.day, s.hh, s.mm, s.ss);
  }
  if (!s.valid) return fix;
  fix.pos = LatLon{s.lat, s.lon};
  fix.speed_mps = s.speed_kmh / 3.6f;
  fix.course_deg = s.course_deg;
  if (s.fix_quality > 0) fix.alt_m = s.alt_m;
  return fix;
}

std::optional<std::int64_t> WallClock::now(Millis now) const {
  const auto& ref = gps_ ? gps_ : rtc_;
  if (!ref) return std::nullopt;
  return ref->unix_s + (now - ref->at) / 1000;
}

std::optional<std::int64_t> unix_from_civil(int year, int month, int day, int hour, int minute,
                                            int second) {
  if (year < 1970 || month < 1 || month > 12 || day < 1 || day > 31 || hour < 0 || hour > 23 ||
      minute < 0 || minute > 59 || second < 0 || second > 60) {
    return std::nullopt;
  }
  // Howard Hinnant's days_from_civil.
  const std::int64_t y = year - (month <= 2 ? 1 : 0);
  const std::int64_t era = (y >= 0 ? y : y - 399) / 400;
  const std::int64_t yoe = y - era * 400;
  const std::int64_t mp = (month + 9) % 12;
  const std::int64_t doy = (153 * mp + 2) / 5 + day - 1;
  const std::int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  const std::int64_t days = era * 146097 + doe - 719468;
  return days * 86400 + hour * 3600 + minute * 60 + second;
}

}  // namespace hog::cc700
