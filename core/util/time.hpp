#pragma once

#include <cstdint>

namespace hog {

// Monotonic milliseconds since boot. Wall clock travels separately as GnssFix::utc_s.
using Millis = std::int64_t;

// A sensor value older than this is treated as missing.
inline constexpr Millis kStaleMs = 3000;

}  // namespace hog
