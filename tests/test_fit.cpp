#include <doctest/doctest.h>

#include <cstdio>
#include <string>
#include <vector>

#include "core/record/fit.hpp"
#include "core/record/fit_reader.hpp"
#include "core/record/fit_scan.hpp"

using namespace hog;

TEST_CASE("fit: CRC-16 check value") {
  const std::string s = "123456789";
  const std::vector<std::uint8_t> v(s.begin(), s.end());
  CHECK(fit_crc(v) == 0xBB3D);
}

TEST_CASE("fit: time and position conversions") {
  CHECK(fit_time(631065600) == 0);
  CHECK(fit_time(1700000000) == 1700000000 - 631065600);
  CHECK(semicircles(0.0) == 0);
  CHECK(semicircles(90.0) == 1073741824);
  CHECK(semicircles(-180.0) == -2147483647 - 1);
}

TEST_CASE("fit: header layout and CRC") {
  FitEncoder enc;
  const auto h = enc.header(1234);
  REQUIRE(h.size() == 14);
  CHECK(h[0] == 14);
  CHECK(h[1] == 0x10);
  CHECK((h[2] | h[3] << 8) == 2132);
  CHECK((h[4] | h[5] << 8 | h[6] << 16 | h[7] << 24) == 1234);
  CHECK(std::string(h.begin() + 8, h.begin() + 12) == ".FIT");
  CHECK(fit_crc(std::span(h.data(), 12)) == (h[12] | h[13] << 8));
}

namespace {

// A short ride: 3 records, a pause, one lap, session and activity.
std::vector<std::uint8_t> sample_file() {
  FitEncoder enc;
  const std::int64_t t0 = 1700000000;
  enc.file_id(t0);
  enc.timer_event(t0, true, false);
  for (int i = 0; i < 3; ++i) {
    FitRecord r;
    r.unix_s = t0 + i;
    r.pos = LatLon{45.0 + i * 1e-4, 7.0};
    r.alt_m = 250.f;
    r.speed_mps = 8.f;
    r.distance_m = 8.0 * i;
    r.hr = 140;
    r.cadence = 90;
    r.power = 200;
    r.temperature_c = 21.f;
    enc.record(r);
  }
  FitRecord sparse;  // no sensors and no fix: invalid values
  sparse.unix_s = t0 + 3;
  sparse.distance_m = 16.0;
  enc.record(sparse);
  enc.timer_event(t0 + 3, false, true);

  LapSummary lap;
  lap.timer_ms = 3000;
  lap.elapsed_ms = 3000;
  lap.distance_m = 16.0;
  lap.avg_speed_mps = 8.f;
  lap.max_speed_mps = 8.f;
  lap.avg_hr = 140;
  lap.max_hr = 140;
  lap.avg_power = 200;
  lap.max_power = 200;
  lap.avg_cadence = 90;
  lap.session_end = true;
  enc.lap(lap, t0, t0 + 3);

  FitSession s;
  s.start_unix_s = t0;
  s.end_unix_s = t0 + 3;
  s.elapsed_ms = 3000;
  s.timer_ms = 3000;
  s.totals.distance_m = 16.0;
  s.totals.avg_speed_mps = 8.f;
  s.totals.max_speed_mps = 8.f;
  s.totals.avg_power = 200;
  s.totals.max_power = 200;
  s.totals.normalized_power = 200;
  s.totals.avg_heart_rate = 140;
  s.totals.max_heart_rate = 140;
  s.totals.avg_cadence = 90;
  s.totals.ascent_m = 12.f;
  s.totals.descent_m = 3.f;
  s.totals.kilojoules = 0.6;
  s.totals.tss = 0.2f;
  s.totals.intensity_factor = 0.8f;
  enc.session(s, 1);
  enc.activity(t0 + 3, 3000);

  auto data = enc.take();
  std::vector<std::uint8_t> file = enc.header(0);
  file.insert(file.end(), data.begin(), data.end());
  fit_finish(file);
  return file;
}

}  // namespace

TEST_CASE("fit: finished file has valid header and file CRC") {
  const auto file = sample_file();
  const std::uint32_t data_size = file[4] | file[5] << 8 | file[6] << 16 | file[7] << 24;
  CHECK(data_size == file.size() - 16);
  CHECK(fit_crc(std::span(file.data(), 12)) == (file[12] | file[13] << 8));
  CHECK(fit_crc(file) == 0);  // CRC over data plus its stored CRC is zero

  // Written for the independent decoder check (test fit_sample_decodes).
  if (std::FILE* f = std::fopen(HOG_BUILD_DIR "/fit_sample.fit", "wb")) {
    std::fwrite(file.data(), 1, file.size(), f);
    std::fclose(f);
  }
}

TEST_CASE("fit: take returns only new bytes and definitions are written once") {
  FitEncoder enc;
  enc.file_id(1700000000);
  const auto first = enc.take();
  CHECK_FALSE(first.empty());
  CHECK(enc.take().empty());
  FitRecord r;
  r.unix_s = 1700000000;
  enc.record(r);
  const auto with_def = enc.take();
  enc.record(r);
  const auto without_def = enc.take();
  CHECK(with_def.size() > without_def.size());
  CHECK((without_def[0] & 0x40) == 0);  // a data message, not a definition
}

TEST_CASE("fit_walk: recorder output walks to the same records as fit_scan") {
  FitEncoder enc;
  auto file = enc.header(0);
  enc.file_id(1700000000);
  enc.timer_event(1700000000, true, false);
  for (int i = 0; i < 30; ++i) {
    FitRecord r;
    r.unix_s = 1700000000 + i;
    r.pos = LatLon{45.0 + i * 1e-4, 7.0};
    r.distance_m = i * 11.1;
    enc.record(r);
  }
  const auto body = enc.take();
  file.insert(file.end(), body.begin(), body.end());
  fit_finish(file);
  int records = 0;
  std::optional<std::uint32_t> last_ts;
  std::optional<std::int64_t> first_lat;
  const FitWalk w = fit_walk(file, [&](const FitMessage& m) {
    if (m.global != 20) return;
    ++records;
    last_ts = m.timestamp;
    if (!first_lat) first_lat = m.sint(0);
  });
  CHECK(w.header_ok);
  CHECK_FALSE(w.stopped_early);
  CHECK(records == static_cast<int>(fit_scan(file).records.size()));
  CHECK(records == 30);
  REQUIRE(last_ts.has_value());
  CHECK(*last_ts + kFitEpochUnix == 1700000029);
  REQUIRE(first_lat.has_value());
  CHECK(*first_lat == doctest::Approx(45.0 * 2147483648.0 / 180.0).epsilon(1e-6));
}
