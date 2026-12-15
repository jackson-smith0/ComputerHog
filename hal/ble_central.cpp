#include "hal/ble_central.hpp"

#include <cstdio>

namespace hog {

std::string to_string(const BleAddress& a) {
  char buf[18];
  std::snprintf(buf, sizeof buf, "%02X:%02X:%02X:%02X:%02X:%02X", a.bytes[0], a.bytes[1],
                a.bytes[2], a.bytes[3], a.bytes[4], a.bytes[5]);
  return buf;
}

namespace {
int hex(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}
}  // namespace

bool parse_ble_address(const std::string& text, std::uint8_t type, BleAddress& out) {
  if (text.size() != 17) return false;
  BleAddress a;
  a.type = type;
  for (std::size_t i = 0; i < 6; ++i) {
    const int hi = hex(text[i * 3]);
    const int lo = hex(text[i * 3 + 1]);
    if (hi < 0 || lo < 0) return false;
    if (i < 5 && text[i * 3 + 2] != ':') return false;
    a.bytes[i] = static_cast<std::uint8_t>(hi * 16 + lo);
  }
  out = a;
  return true;
}

}  // namespace hog
