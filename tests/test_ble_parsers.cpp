#include <doctest/doctest.h>

#include <array>
#include <cstdint>
#include <vector>

#include "core/sensors/ble_parsers.hpp"

using namespace hog;
using Bytes = std::vector<std::uint8_t>;

namespace {
Bytes csc_wheel(std::uint32_t revs, std::uint16_t t) {
  return {0x01, std::uint8_t(revs), std::uint8_t(revs >> 8), std::uint8_t(revs >> 16),
          std::uint8_t(revs >> 24), std::uint8_t(t), std::uint8_t(t >> 8)};
}
Bytes csc_crank(std::uint16_t revs, std::uint16_t t) {
  return {0x02, std::uint8_t(revs), std::uint8_t(revs >> 8), std::uint8_t(t), std::uint8_t(t >> 8)};
}
constexpr float kCirc = 2.105f;
}  // namespace

TEST_CASE("heart rate uint8 and uint16") {
  Bytes a{0x00, 72};
  CHECK(parse_heart_rate(a)->bpm == 72);
  Bytes b{0x01, 0x2C, 0x01};
  CHECK(parse_heart_rate(b)->bpm == 300);
}

TEST_CASE("heart rate contact status") {
  Bytes on{0x06, 70};
  Bytes off{0x04, 70};
  Bytes unsupported{0x00, 70};
  CHECK(*parse_heart_rate(on)->contact == true);
  CHECK(*parse_heart_rate(off)->contact == false);
  CHECK_FALSE(parse_heart_rate(unsupported)->contact.has_value());
}

TEST_CASE("heart rate with rr intervals") {
  Bytes a{0x10, 60, 0x00, 0x04};
  auto m = parse_heart_rate(a);
  REQUIRE(m);
  REQUIRE(m->rr_s.size() == 1);
  CHECK(m->rr_s[0] == doctest::Approx(1.0f));
}

TEST_CASE("heart rate with energy expended before rr intervals") {
  Bytes a{0x18, 60, 0x10, 0x00, 0x00, 0x02};
  auto m = parse_heart_rate(a);
  REQUIRE(m);
  REQUIRE(m->rr_s.size() == 1);
  CHECK(m->rr_s[0] == doctest::Approx(0.5f));
}

TEST_CASE("truncated packets are rejected") {
  CHECK_FALSE(parse_heart_rate(Bytes{}).has_value());
  CHECK_FALSE(parse_heart_rate(Bytes{0x01, 0x2C}).has_value());
  CscDecoder c;
  CHECK_FALSE(c.feed(Bytes{0x01, 0x00, 0x00}, 0, kCirc).has_value());
  PowerDecoder p;
  CHECK_FALSE(p.feed(Bytes{0x20, 0x00, 0xFA, 0x00}, 0).has_value());
}

TEST_CASE("csc first packet only primes") {
  CscDecoder c;
  auto r = c.feed(csc_wheel(100, 0), 0, kCirc);
  REQUIRE(r);
  CHECK_FALSE(r->speed_mps.has_value());
  CHECK(r->distance_delta_m == 0.f);
}

TEST_CASE("csc wheel speed") {
  CscDecoder c;
  c.feed(csc_wheel(100, 0), 0, kCirc);
  auto r = c.feed(csc_wheel(104, 1024), 1000, kCirc);
  REQUIRE(r);
  CHECK(*r->speed_mps == doctest::Approx(8.42f));
  CHECK(r->distance_delta_m == doctest::Approx(8.42f));
}

TEST_CASE("csc wheel time rollover") {
  CscDecoder c;
  c.feed(csc_wheel(100, 65000), 0, kCirc);
  auto r = c.feed(csc_wheel(104, std::uint16_t((65000 + 1024) & 0xFFFF)), 1000, kCirc);
  CHECK(*r->speed_mps == doctest::Approx(8.42f));
}

TEST_CASE("csc wheel revolution rollover") {
  CscDecoder c;
  c.feed(csc_wheel(0xFFFFFFFE, 0), 0, kCirc);
  auto r = c.feed(csc_wheel(2, 1024), 1000, kCirc);
  CHECK(*r->speed_mps == doctest::Approx(8.42f));
}

TEST_CASE("csc crank cadence and rollover") {
  CscDecoder c;
  c.feed(csc_crank(65534, 0), 0, kCirc);
  auto r = c.feed(csc_crank(0, 1024), 1000, kCirc);
  CHECK(*r->cadence_rpm == doctest::Approx(120.f));
  CHECK_FALSE(r->speed_mps.has_value());
}

TEST_CASE("csc repeats value briefly, then reports stopped after 3 s") {
  CscDecoder c;
  c.feed(csc_wheel(100, 0), 0, kCirc);
  c.feed(csc_wheel(104, 1024), 1000, kCirc);
  auto same = c.feed(csc_wheel(104, 1024), 2000, kCirc);
  CHECK(*same->speed_mps == doctest::Approx(8.42f));
  CHECK(same->distance_delta_m == 0.f);
  auto stopped = c.feed(csc_wheel(104, 1024), 4100, kCirc);
  CHECK(*stopped->speed_mps == 0.f);
}

TEST_CASE("csc absurd values are discarded") {
  CscDecoder c;
  c.feed(csc_wheel(100, 0), 0, kCirc);
  auto r = c.feed(csc_wheel(150, 1024), 1000, kCirc);
  CHECK_FALSE(r->speed_mps.has_value());
  CHECK(r->distance_delta_m == 0.f);
}

TEST_CASE("power with crank data") {
  PowerDecoder p;
  auto first = p.feed(Bytes{0x20, 0x00, 0xFA, 0x00, 0x0A, 0x00, 0x00, 0x00}, 0);
  REQUIRE(first);
  CHECK(first->watts == 250);
  CHECK_FALSE(first->cadence_rpm.has_value());
  auto r = p.feed(Bytes{0x20, 0x00, 0xFA, 0x00, 0x0B, 0x00, 0xAB, 0x02}, 700);
  CHECK(r->watts == 250);
  CHECK(*r->cadence_rpm == doctest::Approx(60.f * 1024 / 683));
}

TEST_CASE("power with balance and torque fields before crank data") {
  PowerDecoder p;
  p.feed(Bytes{0x25, 0x00, 0xFA, 0x00, 0x50, 0x10, 0x00, 0x0A, 0x00, 0x00, 0x00}, 0);
  auto r = p.feed(Bytes{0x25, 0x00, 0x2C, 0x01, 0x50, 0x10, 0x00, 0x0B, 0x00, 0xAB, 0x02}, 700);
  CHECK(r->watts == 300);
  CHECK(*r->cadence_rpm == doctest::Approx(60.f * 1024 / 683));
}

TEST_CASE("power with wheel data before crank data") {
  PowerDecoder p;
  Bytes a{0x30, 0x00, 0xC8, 0x00, 1, 0, 0, 0, 0, 0, 0x0A, 0x00, 0x00, 0x00};
  Bytes b{0x30, 0x00, 0xC8, 0x00, 5, 0, 0, 0, 0, 8, 0x0B, 0x00, 0x00, 0x04};
  p.feed(a, 0);
  auto r = p.feed(b, 1000);
  CHECK(r->watts == 200);
  CHECK(*r->cadence_rpm == doctest::Approx(60.f));
}

TEST_CASE("negative power is clamped to zero") {
  PowerDecoder p;
  CHECK(p.feed(Bytes{0x00, 0x00, 0x9C, 0xFF}, 0)->watts == 0);
}

TEST_CASE("battery level") {
  CHECK(*parse_battery_level(Bytes{87}) == 87);
  CHECK_FALSE(parse_battery_level(Bytes{150}).has_value());
  CHECK_FALSE(parse_battery_level(Bytes{}).has_value());
}

TEST_CASE("csc stop longer than the 64 s event clock re-primes instead of spiking") {
  CscDecoder c;
  c.feed(csc_wheel(100, 0), 0, kCirc);
  c.feed(csc_wheel(104, 1024), 1000, kCirc);
  // Stopped at a light: the sensor repeats the same values for 64.1 s.
  for (Millis t = 2000; t <= 65000; t += 1000) c.feed(csc_wheel(104, 1024), t, kCirc);
  // Rolls off: one revolution, event time 65.1 s later wraps to a tiny delta.
  const auto wrapped = std::uint16_t((1024 + 65 * 1024 + 102) & 0xFFFF);
  auto r = c.feed(csc_wheel(105, wrapped), 66100, kCirc);
  REQUIRE(r);
  CHECK(r->distance_delta_m == 0.f);
  CHECK((!r->speed_mps || *r->speed_mps < 5.f));
  // Normal riding resumes from the new anchor.
  auto next = c.feed(csc_wheel(109, std::uint16_t(wrapped + 1024)), 67100, kCirc);
  CHECK(*next->speed_mps == doctest::Approx(8.42f));
}

TEST_CASE("csc reconnect after a 120 s gap does not add the missed distance") {
  CscDecoder c;
  c.feed(csc_wheel(100, 0), 0, kCirc);
  c.feed(csc_wheel(104, 1024), 1000, kCirc);
  // 120 s with no packets at 8 m/s: about 456 revolutions, event time wrapped.
  auto r = c.feed(csc_wheel(560, std::uint16_t(1024 + 120 * 1024)), 121000, kCirc);
  REQUIRE(r);
  CHECK(r->distance_delta_m == 0.f);
  CHECK_FALSE(r->speed_mps.has_value());
}

TEST_CASE("crank cadence after coasting over 64 s does not spike") {
  CscDecoder c;
  c.feed(csc_crank(10, 0), 0, kCirc);
  c.feed(csc_crank(12, 1024), 1000, kCirc);
  auto r = c.feed(csc_crank(13, std::uint16_t(1024 + 66 * 1024)), 67000, kCirc);
  REQUIRE(r);
  CHECK((!r->cadence_rpm || *r->cadence_rpm < 10.f));
}

TEST_CASE("csc packets after a 29 s dropout report the gap's revolutions") {
  // The decoder reports what the wheel did during the gap; DistanceTracker decides how much of
  // it GNSS already covered. A trainer with no GNSS needs all of it.
  CscDecoder c;
  c.feed(csc_wheel(100, 0), 0, kCirc);
  c.feed(csc_wheel(104, 1024), 1000, kCirc);
  auto back = c.feed(csc_wheel(214, std::uint16_t(30 * 1024)), 30000, kCirc);
  REQUIRE(back);
  CHECK(back->distance_delta_m == doctest::Approx(110 * kCirc));
  REQUIRE(back->speed_mps);
  CHECK(*back->speed_mps == doctest::Approx(110 * kCirc / 29));
  auto next = c.feed(csc_wheel(218, std::uint16_t(31 * 1024)), 31000, kCirc);
  REQUIRE(next);
  CHECK(next->distance_delta_m == doctest::Approx(4 * kCirc));
}

TEST_CASE("a sensor that went quiet while the wheel was still keeps its first packet") {
  CscDecoder c;
  c.feed(csc_wheel(100, 0), 0, kCirc);
  c.feed(csc_wheel(104, 1024), 1000, kCirc);
  // Stopped at a light: no notifications for 20 s, then the wheel turns again.
  auto r = c.feed(csc_wheel(105, std::uint16_t(21 * 1024)), 21000, kCirc);
  REQUIRE(r);
  CHECK(r->distance_delta_m == doctest::Approx(kCirc));
}
