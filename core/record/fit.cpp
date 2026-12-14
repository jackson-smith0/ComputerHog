#include "core/record/fit.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace hog {
namespace {

constexpr std::uint8_t kEnum = 0x00, kSint8 = 0x01, kUint8 = 0x02, kUint16 = 0x84, kSint32 = 0x85,
                       kUint32 = 0x86, kUint32z = 0x8C;

// Local message numbers, one per message type we write.
enum Local : std::uint8_t { kFileId, kEvent, kRecord, kLap, kSession, kActivity };

constexpr std::uint16_t kGlobalFileId = 0, kGlobalSession = 18, kGlobalLap = 19, kGlobalRecord = 20,
                        kGlobalEvent = 21, kGlobalActivity = 34;

constexpr std::uint8_t kTimestamp = 253, kMessageIndex = 254;
constexpr int kSportCycling = 2, kSubSportRoad = 7;

constexpr std::array<std::uint16_t, 16> kCrcTable = {
    0x0000, 0xCC01, 0xD801, 0x1400, 0xF001, 0x3C00, 0x2800, 0xE401,
    0xA001, 0x6C00, 0x7800, 0xB401, 0x5000, 0x9C01, 0x8801, 0x4400};

void put16(std::vector<std::uint8_t>& v, std::uint16_t x) {
  v.push_back(static_cast<std::uint8_t>(x));
  v.push_back(static_cast<std::uint8_t>(x >> 8));
}

void put32(std::vector<std::uint8_t>& v, std::uint32_t x) {
  for (int i = 0; i < 4; ++i) v.push_back(static_cast<std::uint8_t>(x >> (8 * i)));
}

std::uint32_t ts(std::int64_t unix_s) {
  return static_cast<std::uint32_t>(std::max<std::int64_t>(0, fit_time(unix_s)));
}

std::optional<double> opt_f(const std::optional<float>& v, double scale, double offset = 0) {
  if (!v) return std::nullopt;
  return (static_cast<double>(*v) + offset) * scale;
}

std::optional<double> opt_i(const std::optional<int>& v) {
  if (!v) return std::nullopt;
  return static_cast<double>(*v);
}

}  // namespace

std::uint16_t fit_crc(std::span<const std::uint8_t> data, std::uint16_t crc) {
  for (std::uint8_t byte : data) {
    std::uint16_t tmp = kCrcTable[crc & 0xF];
    crc = static_cast<std::uint16_t>((crc >> 4) & 0x0FFF);
    crc = static_cast<std::uint16_t>(crc ^ tmp ^ kCrcTable[byte & 0xF]);
    tmp = kCrcTable[crc & 0xF];
    crc = static_cast<std::uint16_t>((crc >> 4) & 0x0FFF);
    crc = static_cast<std::uint16_t>(crc ^ tmp ^ kCrcTable[(byte >> 4) & 0xF]);
  }
  return crc;
}

std::int32_t semicircles(double deg) {
  const double v = std::round(deg * (2147483648.0 / 180.0));
  return static_cast<std::int32_t>(std::clamp(v, -2147483648.0, 2147483647.0));
}

std::vector<std::uint8_t> FitEncoder::header(std::uint32_t data_size) const {
  std::vector<std::uint8_t> h;
  h.push_back(static_cast<std::uint8_t>(kFitHeaderSize));
  h.push_back(0x10);  // protocol 1.0
  put16(h, 2132);     // profile 21.32
  put32(h, data_size);
  for (char c : {'.', 'F', 'I', 'T'}) h.push_back(static_cast<std::uint8_t>(c));
  put16(h, fit_crc(std::span(h.data(), 12)));
  return h;
}

void FitEncoder::define(std::uint8_t local, std::uint16_t global, std::span<const Field> fields) {
  if (defined_[local]) return;
  defined_[local] = true;
  out_.push_back(static_cast<std::uint8_t>(0x40 | local));
  out_.push_back(0);  // reserved
  out_.push_back(0);  // little-endian
  put16(out_, global);
  out_.push_back(static_cast<std::uint8_t>(fields.size()));
  for (const Field& f : fields) {
    out_.push_back(f.num);
    out_.push_back(f.size);
    out_.push_back(f.base);
  }
}

void FitEncoder::u8(std::optional<int> v) {
  out_.push_back(v ? static_cast<std::uint8_t>(std::clamp(*v, 0, 254)) : 0xFF);
}

void FitEncoder::u16(std::optional<double> v) {
  put16(out_, v ? static_cast<std::uint16_t>(std::clamp(std::round(*v), 0.0, 65534.0)) : 0xFFFF);
}

void FitEncoder::u32(std::optional<double> v) {
  put32(out_, v ? static_cast<std::uint32_t>(std::clamp(std::round(*v), 0.0, 4294967294.0))
                : 0xFFFFFFFFu);
}

void FitEncoder::s8(std::optional<int> v) {
  out_.push_back(v ? static_cast<std::uint8_t>(static_cast<std::int8_t>(std::clamp(*v, -127, 126)))
                   : 0x7F);
}

void FitEncoder::s32(std::optional<std::int32_t> v) {
  put32(out_, static_cast<std::uint32_t>(v ? std::min<std::int32_t>(*v, 0x7FFFFFFE) : 0x7FFFFFFF));
}

void FitEncoder::file_id(std::int64_t created_unix_s) {
  static constexpr Field kFields[] = {
      {0, 1, kEnum}, {1, 2, kUint16}, {2, 2, kUint16}, {3, 4, kUint32z}, {4, 4, kUint32}};
  define(kFileId, kGlobalFileId, kFields);
  begin(kFileId);
  u8(4);      // type: activity
  u16(255);   // manufacturer: development
  u16(1);     // product
  put32(out_, 1);  // serial number
  u32(ts(created_unix_s));
}

void FitEncoder::timer_event(std::int64_t unix_s, bool start, bool automatic) {
  static constexpr Field kFields[] = {
      {kTimestamp, 4, kUint32}, {0, 1, kEnum}, {1, 1, kEnum}, {3, 4, kUint32}};
  define(kEvent, kGlobalEvent, kFields);
  begin(kEvent);
  u32(ts(unix_s));
  u8(0);                 // event: timer
  u8(start ? 0 : 4);     // event_type: start or stop_all
  u32(automatic ? 1 : 0);  // data (timer_trigger): manual or auto
}

void FitEncoder::record(const FitRecord& r) {
  static constexpr Field kFields[] = {
      {kTimestamp, 4, kUint32}, {0, 4, kSint32}, {1, 4, kSint32}, {2, 2, kUint16},
      {3, 1, kUint8},           {4, 1, kUint8},  {5, 4, kUint32}, {6, 2, kUint16},
      {7, 2, kUint16},          {13, 1, kSint8}};
  define(kRecord, kGlobalRecord, kFields);
  begin(kRecord);
  u32(ts(r.unix_s));
  s32(r.pos ? std::optional(semicircles(r.pos->lat_deg)) : std::nullopt);
  s32(r.pos ? std::optional(semicircles(r.pos->lon_deg)) : std::nullopt);
  u16(opt_f(r.alt_m, 5, 500));
  u8(r.hr);
  u8(r.cadence);
  u32(r.distance_m * 100);
  u16(opt_f(r.speed_mps, 1000));
  u16(opt_i(r.power));
  s8(r.temperature_c ? std::optional(static_cast<int>(std::lround(*r.temperature_c))) : std::nullopt);
}

void FitEncoder::lap(const LapSummary& l, std::int64_t start_unix_s, std::int64_t end_unix_s) {
  static constexpr Field kFields[] = {
      {kTimestamp, 4, kUint32}, {kMessageIndex, 2, kUint16}, {0, 1, kEnum},    {1, 1, kEnum},
      {2, 4, kUint32},          {7, 4, kUint32},             {8, 4, kUint32},  {9, 4, kUint32},
      {13, 2, kUint16},         {14, 2, kUint16},            {15, 1, kUint8},  {16, 1, kUint8},
      {17, 1, kUint8},          {19, 2, kUint16},            {20, 2, kUint16}, {21, 2, kUint16},
      {22, 2, kUint16},         {24, 1, kEnum},              {25, 1, kEnum}};
  define(kLap, kGlobalLap, kFields);
  begin(kLap);
  u32(ts(end_unix_s));
  u16(l.index);
  u8(9);  // event: lap
  u8(1);  // event_type: stop
  u32(ts(start_unix_s));
  u32(static_cast<double>(l.elapsed_ms));
  u32(static_cast<double>(l.timer_ms));
  u32(l.distance_m * 100);
  u16(opt_f(l.avg_speed_mps, 1000));
  u16(opt_f(l.max_speed_mps, 1000));
  u8(l.avg_hr);
  u8(l.max_hr);
  u8(l.avg_cadence);
  u16(opt_i(l.avg_power));
  u16(opt_i(l.max_power));
  u16(std::round(l.ascent_m));
  u16(std::round(l.descent_m));
  u8(l.session_end ? 7 : 0);  // lap_trigger: session_end or manual
  u8(kSportCycling);
}

void FitEncoder::session(const FitSession& s, int num_laps) {
  static constexpr Field kFields[] = {
      {kTimestamp, 4, kUint32}, {kMessageIndex, 2, kUint16}, {0, 1, kEnum},    {1, 1, kEnum},
      {2, 4, kUint32},          {5, 1, kEnum},               {6, 1, kEnum},    {7, 4, kUint32},
      {8, 4, kUint32},          {9, 4, kUint32},             {14, 2, kUint16}, {15, 2, kUint16},
      {16, 1, kUint8},          {17, 1, kUint8},             {18, 1, kUint8},  {20, 2, kUint16},
      {21, 2, kUint16},         {22, 2, kUint16},            {23, 2, kUint16}, {25, 2, kUint16},
      {26, 2, kUint16},         {28, 1, kEnum},              {34, 2, kUint16}, {35, 2, kUint16},
      {36, 2, kUint16},         {48, 4, kUint32}};
  define(kSession, kGlobalSession, kFields);
  const RideSnapshot& t = s.totals;
  begin(kSession);
  u32(ts(s.end_unix_s));
  u16(0);
  u8(8);  // event: session
  u8(1);  // event_type: stop
  u32(ts(s.start_unix_s));
  u8(kSportCycling);
  u8(kSubSportRoad);
  u32(static_cast<double>(s.elapsed_ms));
  u32(static_cast<double>(s.timer_ms));
  u32(t.distance_m * 100);
  u16(opt_f(t.avg_speed_mps, 1000));
  u16(opt_f(t.max_speed_mps, 1000));
  u8(t.avg_heart_rate);
  u8(t.max_heart_rate);
  u8(t.avg_cadence);
  u16(opt_i(t.avg_power));
  u16(opt_i(t.max_power));
  u16(std::round(t.ascent_m));
  u16(std::round(t.descent_m));
  u16(0);  // first_lap_index
  u16(num_laps);
  u8(0);   // trigger: activity_end
  u16(opt_i(t.normalized_power));
  u16(opt_f(t.tss, 10));
  u16(opt_f(t.intensity_factor, 1000));
  u32(t.kilojoules * 1000);  // total_work in J
}

void FitEncoder::activity(std::int64_t unix_s, Millis timer_ms) {
  static constexpr Field kFields[] = {{kTimestamp, 4, kUint32}, {0, 4, kUint32}, {1, 2, kUint16},
                                      {2, 1, kEnum},            {3, 1, kEnum},   {4, 1, kEnum}};
  define(kActivity, kGlobalActivity, kFields);
  begin(kActivity);
  u32(ts(unix_s));
  u32(static_cast<double>(timer_ms));
  u16(1);   // num_sessions
  u8(0);    // type: manual
  u8(26);   // event: activity
  u8(1);    // event_type: stop
}

std::vector<std::uint8_t> FitEncoder::take() {
  std::vector<std::uint8_t> out;
  out.swap(out_);
  return out;
}

void fit_finish(std::vector<std::uint8_t>& file) {
  if (file.size() < kFitHeaderSize) return;
  const auto data_size = static_cast<std::uint32_t>(file.size() - kFitHeaderSize);
  const auto h = FitEncoder{}.header(data_size);
  std::copy(h.begin(), h.end(), file.begin());
  const std::uint16_t crc = fit_crc(file);
  put16(file, crc);
}

}  // namespace hog
