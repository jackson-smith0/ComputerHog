#include "core/sensors/ble_parsers.hpp"

#include <algorithm>

namespace hog {
namespace {

constexpr float kMaxCadenceRpm = 250.f;
constexpr float kMaxSpeedMps = 35.f;
constexpr Millis kRearmAfterMs = 60000;

// Little-endian reader over a byte span; any read past the end marks it failed.
class Reader {
 public:
  explicit Reader(std::span<const std::uint8_t> d) : d_(d) {}
  bool ok() const { return ok_; }
  std::uint8_t u8() { return static_cast<std::uint8_t>(take(1)); }
  std::uint16_t u16() { return static_cast<std::uint16_t>(take(2)); }
  std::uint32_t u32() { return static_cast<std::uint32_t>(take(4)); }
  std::int16_t s16() { return static_cast<std::int16_t>(u16()); }
  bool has(std::size_t n) const { return ok_ && pos_ + n <= d_.size(); }

 private:
  std::uint64_t take(std::size_t n) {
    if (!has(n)) {
      ok_ = false;
      return 0;
    }
    std::uint64_t v = 0;
    for (std::size_t i = 0; i < n; ++i) v |= std::uint64_t(d_[pos_ + i]) << (8 * i);
    pos_ += n;
    return v;
  }
  std::span<const std::uint8_t> d_;
  std::size_t pos_ = 0;
  bool ok_ = true;
};

}  // namespace

std::optional<HeartRateMeasurement> parse_heart_rate(std::span<const std::uint8_t> data) {
  Reader r(data);
  const std::uint8_t flags = r.u8();
  HeartRateMeasurement m;
  m.bpm = (flags & 0x01) ? r.u16() : r.u8();
  if (flags & 0x04) m.contact = (flags & 0x02) != 0;
  if (flags & 0x08) r.u16();  // energy expended, unused
  if (!r.ok()) return std::nullopt;
  if (flags & 0x10) {
    while (r.has(2)) m.rr_s.push_back(r.u16() / 1024.0f);
  }
  return m;
}

std::optional<float> RevolutionTracker::update(std::uint32_t revs, std::uint16_t event_time,
                                               std::uint32_t revs_mask, float time_unit_s,
                                               Millis now, float max_rps,
                                               std::uint32_t* revs_delta_out) {
  *revs_delta_out = 0;
  // No packet for more than 3 s is a dropout, not coasting (a coasting sensor still sends its
  // unchanged counter). GNSS has filled in the distance meanwhile, so the revolutions from the
  // gap must not be added again: start again from this packet.
  const bool gap = primed_ && now - last_packet_ > kStaleMs;
  last_packet_ = now;
  if (!primed_ || gap) {
    primed_ = true;
    revs_ = revs;
    time_ = event_time;
    last_change_ = now;
    last_rps_.reset();
    return std::nullopt;
  }
  const std::uint32_t drevs = (revs - revs_) & revs_mask;
  const std::uint16_t dtime = static_cast<std::uint16_t>(event_time - time_);
  if (drevs == 0 || dtime == 0) {
    if (now - last_change_ > kStaleMs) last_rps_ = 0.f;
    return last_rps_;
  }
  // The event clock wraps every 64 s. After a minute or more without a new revolution (a long
  // stop, coasting, or a dropout), the wrapped time delta cannot be trusted: start again here.
  if (now - last_change_ >= kRearmAfterMs) {
    revs_ = revs;
    time_ = event_time;
    last_change_ = now;
    last_rps_.reset();
    return std::nullopt;
  }
  const float rps = drevs / (dtime * time_unit_s);
  if (rps > max_rps) {
    // Corrupt or misread packet: drop it but follow the counter so the next one is sane.
    revs_ = revs;
    time_ = event_time;
    return std::nullopt;
  }
  revs_ = revs;
  time_ = event_time;
  last_change_ = now;
  last_rps_ = rps;
  *revs_delta_out = drevs;
  return rps;
}

std::optional<CscReading> CscDecoder::feed(std::span<const std::uint8_t> data, Millis now,
                                           float wheel_circumference_m) {
  Reader r(data);
  const std::uint8_t flags = r.u8();
  std::uint32_t wheel_revs = 0, crank_revs = 0;
  std::uint16_t wheel_time = 0, crank_time = 0;
  if (flags & 0x01) {
    wheel_revs = r.u32();
    wheel_time = r.u16();
  }
  if (flags & 0x02) {
    crank_revs = r.u16();
    crank_time = r.u16();
  }
  if (!r.ok()) return std::nullopt;

  CscReading out;
  std::uint32_t delta = 0;
  if (flags & 0x01) {
    auto rps = wheel_.update(wheel_revs, wheel_time, 0xFFFFFFFFu, 1.0f / 1024, now,
                             kMaxSpeedMps / wheel_circumference_m, &delta);
    if (rps) out.speed_mps = *rps * wheel_circumference_m;
    out.distance_delta_m = delta * wheel_circumference_m;
  }
  if (flags & 0x02) {
    auto rps = crank_.update(crank_revs, crank_time, 0xFFFFu, 1.0f / 1024, now,
                             kMaxCadenceRpm / 60.f, &delta);
    if (rps) out.cadence_rpm = *rps * 60.f;
  }
  return out;
}

std::optional<PowerReading> PowerDecoder::feed(std::span<const std::uint8_t> data, Millis now) {
  Reader r(data);
  const std::uint16_t flags = r.u16();
  PowerReading out;
  out.watts = std::max<int>(0, r.s16());
  if (flags & 0x0001) r.u8();   // pedal power balance
  if (flags & 0x0004) r.u16();  // accumulated torque
  if (flags & 0x0010) {         // wheel revolutions (uint32) + event time (1/2048 s)
    r.u32();
    r.u16();
  }
  std::uint16_t crank_revs = 0, crank_time = 0;
  if (flags & 0x0020) {
    crank_revs = r.u16();
    crank_time = r.u16();
  }
  if (!r.ok()) return std::nullopt;
  if (flags & 0x0020) {
    std::uint32_t delta = 0;
    auto rps = crank_.update(crank_revs, crank_time, 0xFFFFu, 1.0f / 1024, now,
                             kMaxCadenceRpm / 60.f, &delta);
    if (rps) out.cadence_rpm = *rps * 60.f;
  }
  return out;
}

std::optional<int> parse_battery_level(std::span<const std::uint8_t> data) {
  if (data.empty() || data[0] > 100) return std::nullopt;
  return data[0];
}

}  // namespace hog
