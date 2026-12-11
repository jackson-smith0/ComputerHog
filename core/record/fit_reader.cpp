#include "core/record/fit_reader.hpp"

#include <array>
#include <algorithm>
#include <cstring>

namespace hog {
namespace {

struct FieldDef {
  std::uint8_t num, size, base;
};

struct Definition {
  bool valid = false;
  bool big_endian = false;
  std::uint16_t global = 0;
  std::vector<FieldDef> fields;
  std::size_t dev_size = 0;
  std::size_t size = 0;  // fields plus developer fields
};

std::uint64_t read_int(std::span<const std::uint8_t> b, bool big_endian) {
  std::uint64_t v = 0;
  const std::size_t n = std::min<std::size_t>(b.size(), 8);
  for (std::size_t i = 0; i < n; ++i) {
    const std::uint8_t byte = big_endian ? b[n - 1 - i] : b[i];
    v |= static_cast<std::uint64_t>(byte) << (8 * i);
  }
  return v;
}

bool is_signed(std::uint8_t base) {
  switch (base) {
    case 0x01: case 0x83: case 0x85: case 0x8E: return true;
    default: return false;
  }
}

// FIT "invalid" markers by base type.
bool invalid(std::uint64_t v, std::uint8_t base, std::size_t size) {
  switch (base) {
    case 0x01: return v == 0x7F;
    case 0x83: return v == 0x7FFF;
    case 0x85: return v == 0x7FFFFFFF;
    case 0x8E: return v == 0x7FFFFFFFFFFFFFFFULL;
    case 0x0A: case 0x8B: case 0x8C: case 0x90: return v == 0;  // uint8z, uint16z, uint32z, uint64z
    default: return v == (size >= 8 ? ~0ULL : (1ULL << (8 * size)) - 1);
  }
}

const FitField* find(std::span<const FitField> fields, std::uint8_t num) {
  for (const auto& f : fields) {
    if (f.num == num) return &f;
  }
  return nullptr;
}

}  // namespace

std::optional<std::uint64_t> FitMessage::uint(std::uint8_t num) const {
  const FitField* f = find(fields, num);
  if (f == nullptr || f->raw.empty() || f->raw.size() > 8) return std::nullopt;
  // Arrays: only the first element is read.
  std::size_t size = f->raw.size();
  switch (f->base_type) {
    case 0x84: case 0x83: case 0x8B: size = 2; break;
    case 0x86: case 0x85: case 0x8C: case 0x88: size = 4; break;
    case 0x8E: case 0x8F: case 0x90: case 0x89: size = 8; break;
    default: size = 1; break;
  }
  if (size > f->raw.size()) return std::nullopt;
  const std::uint64_t v = read_int(f->raw.first(size), big_endian);
  if (invalid(v, f->base_type, size)) return std::nullopt;
  return v;
}

std::optional<std::int64_t> FitMessage::sint(std::uint8_t num) const {
  const auto u = uint(num);
  if (!u) return std::nullopt;
  const FitField* f = find(fields, num);
  std::int64_t v = static_cast<std::int64_t>(*u);
  if (is_signed(f->base_type)) {
    std::size_t bits = 8;
    switch (f->base_type) {
      case 0x83: bits = 16; break;
      case 0x85: bits = 32; break;
      case 0x8E: bits = 64; break;
      default: break;
    }
    if (bits < 64 && ((v >> (bits - 1)) & 1)) v -= static_cast<std::int64_t>(1ULL << bits);
  }
  return v;
}

std::optional<std::string> FitMessage::str(std::uint8_t num) const {
  const FitField* f = find(fields, num);
  if (f == nullptr || f->base_type != 0x07) return std::nullopt;
  std::string s(reinterpret_cast<const char*>(f->raw.data()), f->raw.size());
  if (const auto nul = s.find('\0'); nul != std::string::npos) s.resize(nul);
  if (s.empty()) return std::nullopt;
  return s;
}

FitWalk fit_walk(std::span<const std::uint8_t> file, const std::function<void(const FitMessage&)>& on) {
  return fit_walk_until(file, [&on](const FitMessage& m) {
    on(m);
    return true;
  });
}

FitWalk fit_walk_until(std::span<const std::uint8_t> file, const std::function<bool(const FitMessage&)>& on) {
  FitWalk out;
  if (file.size() < 12) return out;
  const std::size_t hsize = file[0];
  if (hsize < 12 || file.size() < hsize || std::memcmp(file.data() + 8, ".FIT", 4) != 0) return out;
  out.header_ok = true;
  const auto data_size = static_cast<std::uint32_t>(read_int(file.subspan(4, 4), false));
  std::size_t end = file.size();
  if (data_size > 0 && hsize + data_size <= file.size()) end = hsize + data_size;

  std::array<Definition, 16> defs{};
  std::optional<std::uint32_t> last_ts;
  std::vector<FitField> fields;
  std::size_t pos = hsize;
  out.whole_end = pos;
  while (pos < end) {
    const std::uint8_t h = file[pos];
    std::uint8_t local = 0;
    std::optional<std::uint32_t> compressed_ts;
    if (h & 0x80) {
      local = (h >> 5) & 0x03;
      const std::uint32_t offset = h & 0x1F;
      if (!last_ts) {
        out.stopped_early = true;
        break;
      }
      std::uint32_t ts = (*last_ts & ~0x1Fu) + offset;
      if (offset < (*last_ts & 0x1Fu)) ts += 0x20;
      compressed_ts = ts;
    } else if (h & 0x40) {
      local = h & 0x0F;
      if (pos + 6 > end) {
        out.stopped_early = true;
        break;
      }
      Definition d;
      d.valid = true;
      d.big_endian = file[pos + 2] == 1;
      d.global = static_cast<std::uint16_t>(read_int(file.subspan(pos + 3, 2), d.big_endian));
      const std::size_t n = file[pos + 5];
      std::size_t p = pos + 6;
      if (p + n * 3 > end) {
        out.stopped_early = true;
        break;
      }
      for (std::size_t i = 0; i < n; ++i, p += 3) {
        const FieldDef f{file[p], file[p + 1], file[p + 2]};
        d.fields.push_back(f);
        d.size += f.size;
      }
      if (h & 0x20) {  // developer fields: sizes only, values skipped
        if (p + 1 > end) {
          out.stopped_early = true;
          break;
        }
        const std::size_t nd = file[p++];
        if (p + nd * 3 > end) {
          out.stopped_early = true;
          break;
        }
        for (std::size_t i = 0; i < nd; ++i, p += 3) d.dev_size += file[p + 1];
        d.size += d.dev_size;
      }
      defs[local] = std::move(d);
      pos = p;
      out.whole_end = pos;
      continue;
    } else {
      local = h & 0x0F;
    }
    const Definition& d = defs[local];
    if (!d.valid || pos + 1 + d.size > end) {
      out.stopped_early = true;
      break;
    }
    fields.clear();
    std::size_t p = pos + 1;
    for (const FieldDef& f : d.fields) {
      fields.push_back({f.num, f.base, file.subspan(p, f.size)});
      p += f.size;
    }
    FitMessage m;
    m.global = d.global;
    m.fields = fields;
    m.big_endian = d.big_endian;
    if (compressed_ts) {
      m.timestamp = compressed_ts;
    } else if (const auto t = m.uint(253)) {
      m.timestamp = static_cast<std::uint32_t>(*t);
    }
    if (m.timestamp) last_ts = m.timestamp;
    if (!on(m)) {
      out.stopped_early = true;
      break;
    }
    pos += 1 + d.size;
    out.whole_end = pos;
  }
  return out;
}

}  // namespace hog
