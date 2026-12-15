#include <doctest/doctest.h>

#include <cstdint>
#include <vector>

#include "platform/cc700pro/main/device_inputs.hpp"

using namespace hog;
using namespace hog::cc700;

namespace {

// A frame as the helper chip sends it: header, payload, two CRC bytes (the link checks the CRC
// before decode_helper_frame sees the frame, so their value does not matter here).
std::vector<std::uint8_t> frame(std::uint8_t cmd, std::vector<std::uint8_t> payload) {
  std::vector<std::uint8_t> f{0xA5, static_cast<std::uint8_t>(payload.size() + 4), 0x6F, 0xF1, 0x04, cmd};
  f.insert(f.end(), payload.begin(), payload.end());
  f.push_back(0);
  f.push_back(0);
  return f;
}

}  // namespace

TEST_CASE("cc700: battery frame from c606-oss HARDWARE.md") {
  // A5 0C 6F F1 04 00 52 FF FF FF F7 10 64 FF: 4343 mV, 100 %
  const auto f = frame(0x00, {0x52, 0xFF, 0xFF, 0xFF, 0xF7, 0x10, 0x64, 0xFF});
  const HelperFrame h = decode_helper_frame(f);
  CHECK(h.kind == HelperFrame::Kind::kBattery);
  CHECK(h.battery_mv == 4343);
  CHECK(h.battery_pct == 100);
}

TEST_CASE("cc700: battery not measured yet is ignored") {
  const auto f = frame(0x00, {0x52, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF});
  CHECK(decode_helper_frame(f).kind == HelperFrame::Kind::kOther);
}

TEST_CASE("cc700: rtc frame from c606-oss HARDWARE.md") {
  // ss mm hh dd MM yy = 00 3A 0C 91 08 7E: 2026-09-17 12:58:00 UTC
  const auto f = frame(0x00, {0x53, 0xFF, 0x00, 0x3A, 0x0C, 0x91, 0x08, 0x7E});
  const HelperFrame h = decode_helper_frame(f);
  REQUIRE(h.kind == HelperFrame::Kind::kRtc);
  CHECK(h.rtc_valid);
  CHECK(h.rtc_unix_s == 1789649880);
  CHECK(h.rtc_raw[0] == 0x00);
  CHECK(h.rtc_raw[5] == 0x7E);
}

TEST_CASE("cc700: an all-zero rtc frame is still an rtc frame, marked invalid") {
  const HelperFrame h = decode_helper_frame(frame(0x00, {0x53, 0xFF, 0, 0, 0, 0, 0, 0}));
  REQUIRE(h.kind == HelperFrame::Kind::kRtc);  // so the boot log shows it
  CHECK_FALSE(h.rtc_valid);
  const HelperFrame m = decode_helper_frame(frame(0x00, {0x53, 0xFF, 0, 0, 0, 0x01, 0x0C, 0x7E}));
  REQUIRE(m.kind == HelperFrame::Kind::kRtc);  // month byte 12 is month 13
  CHECK_FALSE(m.rtc_valid);
  CHECK(m.rtc_raw[4] == 0x0C);
}

TEST_CASE("cc700: charge status frame from c606-oss HARDWARE.md") {
  // A5 0C 6F F1 04 10 F0 02 00 00 00 00 00 00 on battery
  const HelperFrame off = decode_helper_frame(frame(0x10, {0xF0, 0x02, 0x00, 0, 0, 0, 0, 0}));
  REQUIRE(off.kind == HelperFrame::Kind::kChargeStatus);
  CHECK(off.charge_status == 0);
  const HelperFrame on = decode_helper_frame(frame(0x10, {0xF0, 0x02, 0x01, 0, 0, 0, 0, 0}));
  REQUIRE(on.kind == HelperFrame::Kind::kChargeStatus);
  CHECK(on.charge_status == 1);
  // F0 with another sub byte is something else.
  CHECK(decode_helper_frame(frame(0x10, {0xF0, 0x03, 0x01, 0, 0, 0, 0, 0})).kind ==
        HelperFrame::Kind::kOther);
}

TEST_CASE("cc700: baro frame from c606-oss HARDWARE.md") {
  // F1 03, temperature AD 0B = 29.89 C, pressure BC 2B 92 00 = 957.9 hPa
  const auto f = frame(0x10, {0xF1, 0x03, 0xAD, 0x0B, 0xBC, 0x2B, 0x92, 0x00});
  const HelperFrame h = decode_helper_frame(f);
  REQUIRE(h.kind == HelperFrame::Kind::kBaro);
  CHECK(h.temp_c == doctest::Approx(29.89f));
  CHECK(h.pressure_pa == doctest::Approx(95793.0f).epsilon(0.0001));
}

TEST_CASE("cc700: key and power-on reply frames") {
  // 49 <idx> 00 00 00 00 <evt> 80
  const HelperFrame k = decode_helper_frame(frame(0x10, {0x49, 0x02, 0, 0, 0, 0, 0x04, 0x80}));
  CHECK(k.kind == HelperFrame::Kind::kKey);
  CHECK(k.key == 2);
  CHECK(k.key_event == 4);
  const HelperFrame ack = decode_helper_frame(frame(0x10, {0xE2, 0x02, 0x00, 0, 0xFF, 0x04, 0, 0xFF}));
  CHECK(ack.kind == HelperFrame::Kind::kPowerAck);
}

TEST_CASE("cc700: short frames and other sensor streams are not misread") {
  CHECK(decode_helper_frame(std::vector<std::uint8_t>{0xA5, 0x04, 0x6F}).kind == HelperFrame::Kind::kOther);
  CHECK(decode_helper_frame(frame(0x10, {0x49, 0x02})).kind == HelperFrame::Kind::kOther);
  // F1 01 is the accelerometer
  CHECK(decode_helper_frame(frame(0x10, {0xF1, 0x01, 1, 2, 3, 4, 5, 6})).kind == HelperFrame::Kind::kOther);
}

TEST_CASE("cc700: keys map to Power, Lap and Start") {
  KeyTranslator t;
  auto e = t.on_event(0, 1, 0);
  REQUIRE(e);
  CHECK(e->key == Key::kPower);
  CHECK(e->press == Press::kShort);
  e = t.on_event(1, 1, 0);
  REQUIRE(e);
  CHECK(e->key == Key::kLap);
  e = t.on_event(2, 1, 0);
  REQUIRE(e);
  CHECK(e->key == Key::kStart);
  CHECK_FALSE(t.on_event(3, 1, 0));
}

TEST_CASE("cc700: a held key gives one long press") {
  KeyTranslator t;
  auto e = t.on_event(2, 4, 500);
  REQUIRE(e);
  CHECK(e->press == Press::kLong);
  CHECK_FALSE(t.on_event(2, 4, 750));
  CHECK_FALSE(t.on_event(2, 4, 1000));
  CHECK_FALSE(t.on_event(2, 5, 1100));
  e = t.on_event(2, 4, 3000);
  REQUIRE(e);
  CHECK(e->press == Press::kLong);
}

TEST_CASE("cc700: holding Power asks to switch off once") {
  KeyTranslator t;
  t.on_event(0, 4, 500);
  CHECK_FALSE(t.take_power_off(4000));
  CHECK(t.take_power_off(4500));
  CHECK_FALSE(t.take_power_off(5000));
  t.on_event(0, 5, 5200);
  CHECK_FALSE(t.take_power_off(9000));
}

TEST_CASE("cc700: releasing Power early does not switch off") {
  KeyTranslator t;
  t.on_event(0, 4, 500);
  t.on_event(0, 5, 2000);
  CHECK_FALSE(t.take_power_off(10000));
}

TEST_CASE("cc700: nmea state to gnss fix") {
  NmeaState s;
  s.valid = true;
  s.fix_quality = 1;
  s.sats_used = 9;
  s.hdop = 0.9f;
  s.lat = 47.5;
  s.lon = -122.25;
  s.alt_m = 120.f;
  s.speed_kmh = 36.f;
  s.course_deg = 90.f;
  s.hh = 12;
  s.mm = 58;
  s.ss = 0;
  s.day = 17;
  s.mon = 9;
  s.year2 = 26;
  const GnssFix f = to_gnss_fix(s, 1234);
  CHECK(f.t == 1234);
  CHECK(f.valid);
  CHECK(f.pos.lat_deg == doctest::Approx(47.5));
  CHECK(f.pos.lon_deg == doctest::Approx(-122.25));
  REQUIRE(f.speed_mps);
  CHECK(*f.speed_mps == doctest::Approx(10.f));
  REQUIRE(f.alt_m);
  CHECK(*f.alt_m == doctest::Approx(120.f));
  CHECK(f.sats == 9);
  REQUIRE(f.utc_s);
  CHECK(*f.utc_s == 1789649880);
}

TEST_CASE("cc700: no fix keeps the time but no position") {
  NmeaState s;
  s.hh = 1;
  s.day = 1;
  s.mon = 1;
  s.year2 = 27;
  const GnssFix f = to_gnss_fix(s, 0);
  CHECK_FALSE(f.valid);
  CHECK_FALSE(f.speed_mps);
  CHECK_FALSE(f.alt_m);
  REQUIRE(f.utc_s);
  CHECK(*f.utc_s == 1798765200);
  NmeaState empty;
  CHECK_FALSE(to_gnss_fix(empty, 0).utc_s);
}

TEST_CASE("cc700: clock prefers gps over the helper chip") {
  WallClock c;
  CHECK_FALSE(c.now(0));
  c.set_from_rtc(1000, 0);
  CHECK(*c.now(5000) == 1005);
  c.set_from_gps(2000, 6000);
  CHECK(*c.now(8000) == 2002);
  c.set_from_rtc(1500, 9000);
  CHECK(*c.now(9000) == 2003);
}

TEST_CASE("cc700: unix_from_civil") {
  CHECK(*unix_from_civil(1970, 1, 1, 0, 0, 0) == 0);
  CHECK(*unix_from_civil(2000, 2, 29, 0, 0, 0) == 951782400);
  CHECK_FALSE(unix_from_civil(2026, 13, 1, 0, 0, 0));
  CHECK_FALSE(unix_from_civil(2026, 1, 0, 0, 0, 0));
}

TEST_CASE("cc700: an RTC that was never set is not trusted") {
  CHECK_FALSE(hog::cc700::rtc_plausible(*hog::cc700::unix_from_civil(2000, 1, 1, 0, 0, 0)));
  CHECK_FALSE(hog::cc700::rtc_plausible(*hog::cc700::unix_from_civil(2025, 12, 31, 23, 59, 59)));
  CHECK(hog::cc700::rtc_plausible(*hog::cc700::unix_from_civil(2026, 1, 1, 0, 0, 0)));
  CHECK(hog::cc700::rtc_plausible(*hog::cc700::unix_from_civil(2026, 12, 15, 18, 0, 0)));
  CHECK(hog::cc700::rtc_plausible(*hog::cc700::unix_from_civil(2099, 12, 31, 23, 59, 59)));
  CHECK_FALSE(hog::cc700::rtc_plausible(*hog::cc700::unix_from_civil(2100, 1, 1, 0, 0, 0)));
}
