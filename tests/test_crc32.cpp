#include <doctest/doctest.h>

#include <string_view>

#include "core/transfer/crc32.hpp"

TEST_CASE("crc32: check value") {
  const std::string_view s = "123456789";
  const auto* p = reinterpret_cast<const std::uint8_t*>(s.data());
  CHECK(hog::crc32({p, s.size()}) == 0xCBF43926u);
  // In pieces, as the receiver computes it while data arrives.
  std::uint32_t c = hog::crc32_update(hog::kCrc32Init, {p, 4});
  c = hog::crc32_update(c, {p + 4, 5});
  CHECK(hog::crc32_final(c) == 0xCBF43926u);
  CHECK(hog::crc32({}) == 0);
}
