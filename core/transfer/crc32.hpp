#pragma once

#include <cstdint>
#include <span>

namespace hog {

// CRC-32 as used by zip and PNG (reflected, polynomial 0xEDB88320).
inline constexpr std::uint32_t kCrc32Init = 0xFFFFFFFFu;
std::uint32_t crc32_update(std::uint32_t crc, std::span<const std::uint8_t> bytes);
inline std::uint32_t crc32_final(std::uint32_t crc) { return crc ^ 0xFFFFFFFFu; }
inline std::uint32_t crc32(std::span<const std::uint8_t> bytes) {
  return crc32_final(crc32_update(kCrc32Init, bytes));
}

}  // namespace hog
