#include "core/record/fit_scan.hpp"

#include "core/record/fit_reader.hpp"

namespace hog {

FitScan fit_scan(std::span<const std::uint8_t> file) {
  FitScan out;
  bool seen_file_id = false;
  const FitWalk w = fit_walk_until(file, [&out, &seen_file_id](const FitMessage& m) {
    switch (m.global) {
      case 0:  // file_id
        if (seen_file_id) return false;
        seen_file_id = true;
        if (auto c = m.uint(4)) out.time_created = static_cast<std::uint32_t>(*c);
        break;
      case 20: {  // record
        FitRecord r;
        r.unix_s = static_cast<std::int64_t>(m.timestamp.value_or(0)) + kFitEpochUnix;
        if (!out.records.empty() && r.unix_s <= out.records.back().unix_s) return false;
        if (auto lat = m.sint(0), lon = m.sint(1); lat && lon) {
          r.pos = LatLon{*lat * (180.0 / 2147483648.0), *lon * (180.0 / 2147483648.0)};
        }
        if (auto a = m.uint(2)) r.alt_m = static_cast<float>(*a / 5.0 - 500.0);
        if (auto x = m.uint(3)) r.hr = static_cast<int>(*x);
        if (auto x = m.uint(4)) r.cadence = static_cast<int>(*x);
        r.distance_m = static_cast<double>(m.uint(5).value_or(0)) / 100.0;
        if (auto x = m.uint(6)) r.speed_mps = static_cast<float>(*x / 1000.0);
        if (auto x = m.uint(7)) r.power = static_cast<int>(*x);
        if (auto x = m.sint(13)) r.temperature_c = static_cast<float>(*x);
        out.records.push_back(r);
        break;
      }
      case 21:  // event
        if (m.uint(0) == 0u) {
          if (m.uint(1) == 0u) {
            ++out.timer_starts;
            out.timer_running = true;
            if (!out.first_timer_start_unix_s && m.timestamp) {
              out.first_timer_start_unix_s = static_cast<std::int64_t>(*m.timestamp) + kFitEpochUnix;
            }
          } else {
            ++out.timer_stops;
            out.timer_running = false;
          }
        }
        break;
      case 19:
        ++out.laps;
        out.records_before_last_lap = out.records.size();
        break;
      case 18:
        ++out.sessions;
        out.session_distance_m = static_cast<double>(m.uint(9).value_or(0)) / 100.0;
        if (auto t = m.uint(2)) out.session_start_unix_s = static_cast<std::int64_t>(*t) + kFitEpochUnix;
        out.session_timer_s = static_cast<double>(m.uint(8).value_or(0)) / 1000.0;
        break;
      case 34:
        ++out.activities;
        out.complete = true;
        break;
      default:
        break;
    }
    return true;
  });
  out.header_ok = w.header_ok;
  out.whole_end = w.whole_end;
  return out;
}

}  // namespace hog
