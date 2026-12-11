#include "core/record/fit_scan.hpp"

#include <array>
#include <string_view>

namespace hog {
namespace {

struct FieldDef {
  std::uint8_t num, size, base;
};

struct Definition {
  bool valid = false;
  std::uint16_t global = 0;
  std::vector<FieldDef> fields;
  std::size_t size = 0;
};

std::uint64_t read_le(const std::uint8_t* p, std::size_t n) {
  std::uint64_t v = 0;
  for (std::size_t i = 0; i < n; ++i) v |= static_cast<std::uint64_t>(p[i]) << (8 * i);
  return v;
}

bool invalid(std::uint64_t v, const FieldDef& f) {
  switch (f.base) {
    case 0x01: return v == 0x7F;
    case 0x83: return v == 0x7FFF;
    case 0x85: return v == 0x7FFFFFFF;
    case 0x8C: return v == 0;
    default: return v == (f.size >= 8 ? ~0ULL : (1ULL << (8 * f.size)) - 1);
  }
}

// Field values of one data message, by field number. Absent or invalid fields are empty.
class Values {
 public:
  Values(const Definition& d, const std::uint8_t* p) {
    for (const FieldDef& f : d.fields) {
      if (f.size <= 8) {
        const std::uint64_t v = read_le(p, f.size);
        if (!invalid(v, f)) vals_[f.num] = Entry{true, v, f.size};
      }
      p += f.size;
    }
  }
  std::optional<std::uint64_t> u(std::uint8_t num) const {
    if (!vals_[num].present) return std::nullopt;
    return vals_[num].v;
  }
  std::optional<std::int64_t> s(std::uint8_t num) const {
    if (!vals_[num].present) return std::nullopt;
    const int bits = 8 * vals_[num].size;
    std::int64_t v = static_cast<std::int64_t>(vals_[num].v);
    if (bits < 64 && (v >> (bits - 1)) & 1) v -= (1LL << bits);
    return v;
  }

 private:
  struct Entry {
    bool present = false;
    std::uint64_t v = 0;
    int size = 0;
  };
  std::array<Entry, 256> vals_{};
};

}  // namespace

FitScan fit_scan(std::span<const std::uint8_t> file) {
  FitScan out;
  if (file.size() < kFitHeaderSize) return out;
  const std::size_t hsize = file[0];
  if (hsize < 12 || file.size() < hsize ||
      std::string_view(reinterpret_cast<const char*>(file.data()) + 8, 4) != ".FIT") {
    return out;
  }
  out.header_ok = true;
  const std::uint32_t data_size = static_cast<std::uint32_t>(read_le(file.data() + 4, 4));
  std::size_t end = file.size();
  if (data_size > 0 && hsize + data_size <= file.size()) end = hsize + data_size;

  std::array<Definition, 16> defs{};
  std::size_t pos = hsize;
  out.whole_end = pos;
  while (pos < end) {
    const std::uint8_t h = file[pos];
    if (h & 0x80) break;  // compressed timestamp headers are never written by us
    const std::uint8_t local = h & 0x0F;
    if (h & 0x40) {
      if (h & 0x20 || pos + 6 > end) break;  // developer fields unsupported
      const std::size_t n = file[pos + 5];
      if (pos + 6 + n * 3 > end || file[pos + 2] != 0) break;
      Definition d;
      d.valid = true;
      d.global = static_cast<std::uint16_t>(read_le(&file[pos + 3], 2));
      for (std::size_t i = 0; i < n; ++i) {
        const FieldDef f{file[pos + 6 + i * 3], file[pos + 7 + i * 3], file[pos + 8 + i * 3]};
        d.fields.push_back(f);
        d.size += f.size;
      }
      defs[local] = std::move(d);
      pos += 6 + n * 3;
      out.whole_end = pos;
      continue;
    }
    const Definition& d = defs[local];
    if (!d.valid || pos + 1 + d.size > end) break;
    const Values v(d, &file[pos + 1]);
    switch (d.global) {
      case 20: {  // record
        FitRecord r;
        r.unix_s = static_cast<std::int64_t>(v.u(253).value_or(0)) + kFitEpochUnix;
        if (auto lat = v.s(0), lon = v.s(1); lat && lon) {
          r.pos = LatLon{*lat * (180.0 / 2147483648.0), *lon * (180.0 / 2147483648.0)};
        }
        if (auto a = v.u(2)) r.alt_m = static_cast<float>(*a / 5.0 - 500.0);
        if (auto x = v.u(3)) r.hr = static_cast<int>(*x);
        if (auto x = v.u(4)) r.cadence = static_cast<int>(*x);
        r.distance_m = static_cast<double>(v.u(5).value_or(0)) / 100.0;
        if (auto x = v.u(6)) r.speed_mps = static_cast<float>(*x / 1000.0);
        if (auto x = v.u(7)) r.power = static_cast<int>(*x);
        if (auto x = v.s(13)) r.temperature_c = static_cast<float>(*x);
        out.records.push_back(r);
        break;
      }
      case 21:  // event
        if (v.u(0) == 0u) {
          if (v.u(1) == 0u) {
            ++out.timer_starts;
            if (!out.first_timer_start_unix_s && v.u(253)) {
              out.first_timer_start_unix_s = static_cast<std::int64_t>(*v.u(253)) + kFitEpochUnix;
            }
          } else {
            ++out.timer_stops;
          }
        }
        break;
      case 19:
        ++out.laps;
        out.records_before_last_lap = out.records.size();
        break;
      case 18:
        ++out.sessions;
        out.session_distance_m = static_cast<double>(v.u(9).value_or(0)) / 100.0;
        break;
      case 34:
        ++out.activities;
        out.complete = true;
        break;
      default:
        break;
    }
    pos += 1 + d.size;
    out.whole_end = pos;
  }
  return out;
}

}  // namespace hog
