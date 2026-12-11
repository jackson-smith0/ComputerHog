#pragma once

#include <bitset>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "core/ride/lap.hpp"
#include "core/ride/snapshot.hpp"
#include "core/util/geo.hpp"

namespace hog {

// Minimal FIT activity encoder, written from the public FIT protocol description.
// Protocol 1.0, profile 21.32, little-endian, no developer fields.

// Garmin CRC-16 (CRC-16/ARC), continuing from `crc`.
std::uint16_t fit_crc(std::span<const std::uint8_t> data, std::uint16_t crc = 0);
// FIT timestamps count seconds from 1989-12-31T00:00:00Z.
inline constexpr std::int64_t kFitEpochUnix = 631065600;
inline std::int64_t fit_time(std::int64_t unix_s) { return unix_s - kFitEpochUnix; }
std::int32_t semicircles(double deg);

struct FitRecord {
  std::int64_t unix_s = 0;
  std::optional<LatLon> pos;
  std::optional<float> alt_m;
  std::optional<float> speed_mps;
  std::optional<float> temperature_c;
  double distance_m = 0;
  std::optional<int> hr;
  std::optional<int> cadence;
  std::optional<int> power;
};

struct FitSession {
  std::int64_t start_unix_s = 0;
  std::int64_t end_unix_s = 0;
  Millis elapsed_ms = 0;
  Millis timer_ms = 0;
  RideSnapshot totals;  // distance, speeds, HR, power, cadence, ascent, descent, kJ, TSS, IF
};

inline constexpr std::size_t kFitHeaderSize = 14;

// Builds FIT messages into an internal buffer. Each message type's definition is written
// before its first data message.
class FitEncoder {
 public:
  std::vector<std::uint8_t> header(std::uint32_t data_size) const;
  void file_id(std::int64_t created_unix_s);
  // Timer start (start = true) or stop. `automatic` marks auto-pause.
  void timer_event(std::int64_t unix_s, bool start, bool automatic);
  void record(const FitRecord& r);
  void lap(const LapSummary& l, std::int64_t start_unix_s, std::int64_t end_unix_s);
  void session(const FitSession& s, int num_laps);
  void activity(std::int64_t unix_s, Millis timer_ms);
  // Bytes produced since the last call.
  std::vector<std::uint8_t> take();

 private:
  struct Field {
    std::uint8_t num, size, base;
  };
  void define(std::uint8_t local, std::uint16_t global, std::span<const Field> fields);
  void begin(std::uint8_t local) { out_.push_back(local); }
  void u8(std::optional<int> v);
  void u16(std::optional<double> v);
  void u32(std::optional<double> v);
  void s8(std::optional<int> v);
  void s32(std::optional<std::int32_t> v);

  std::vector<std::uint8_t> out_;
  std::bitset<16> defined_;
};

// Sets the header's data size and header CRC, then appends the file CRC.
// `file` holds the 14-byte header followed by the data messages.
void fit_finish(std::vector<std::uint8_t>& file);

}  // namespace hog
