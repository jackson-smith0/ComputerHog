#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace hog {

struct FitField {
  std::uint8_t num = 0;
  std::uint8_t base_type = 0;
  std::span<const std::uint8_t> raw;
};

// One data message. Accessors give nothing for a missing field or the FIT "invalid" value.
struct FitMessage {
  std::uint16_t global = 0;
  std::optional<std::uint32_t> timestamp;  // field 253, or from a compressed-timestamp header
  std::span<const FitField> fields;
  bool big_endian = false;

  std::optional<std::uint64_t> uint(std::uint8_t num) const;
  std::optional<std::int64_t> sint(std::uint8_t num) const;
  std::optional<std::string> str(std::uint8_t num) const;
};

struct FitWalk {
  bool header_ok = false;
  std::size_t whole_end = 0;  // offset just past the last whole message
  bool stopped_early = false; // a message was cut short or could not be read
};

// Calls `on` for every data message of a FIT file. Handles normal and compressed-timestamp
// headers, both byte orders, and skips developer fields. Stops at the first incomplete or
// unreadable message, so a file cut short reads up to its last whole message.
FitWalk fit_walk(std::span<const std::uint8_t> file, const std::function<void(const FitMessage&)>& on);
// The same, but stops before the first message for which `on` returns false (`whole_end` is
// then the start of that message, and `stopped_early` is set).
FitWalk fit_walk_until(std::span<const std::uint8_t> file, const std::function<bool(const FitMessage&)>& on);

}  // namespace hog
