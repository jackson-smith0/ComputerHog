#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

// SHA-1 and base64, only for the WebSocket handshake of the simulator's phone bridge.
namespace hog {

std::array<std::uint8_t, 20> sha1(std::span<const std::uint8_t> data);
std::string base64(std::span<const std::uint8_t> data);
// Sec-WebSocket-Accept for a Sec-WebSocket-Key (RFC 6455 section 4.2.2).
std::string websocket_accept(std::string_view key);

}  // namespace hog
