#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "platform/host/sha1.hpp"

namespace hog {

// A one-client WebSocket server on 127.0.0.1, for the simulator's phone bridge. Binary messages
// only; answers pings, ignores text. Plain POSIX sockets, no dependencies.
class WsServer {
 public:
  struct Event {
    enum Kind { kConnected, kMessage, kClosed } kind;
    std::vector<std::uint8_t> data;
  };

  WsServer() = default;
  ~WsServer();
  WsServer(const WsServer&) = delete;
  WsServer& operator=(const WsServer&) = delete;

  // Port 0 picks a free one; port() then says which.
  bool listen(std::uint16_t port);
  std::uint16_t port() const { return port_; }
  bool has_client() const { return client_ >= 0 && open_; }
  // Waits up to `timeout_ms` for something to happen and returns what did.
  std::vector<Event> poll(int timeout_ms);
  // Sends one binary message to the client. False without a client.
  bool send(std::span<const std::uint8_t> data);

 private:
  void drop_client(std::vector<Event>& events);
  bool handshake(std::vector<Event>& events);
  void read_frames(std::vector<Event>& events);
  bool send_frame(std::uint8_t opcode, std::span<const std::uint8_t> data);

  int listen_fd_ = -1;
  int client_ = -1;
  bool open_ = false;  // handshake done
  std::uint16_t port_ = 0;
  std::vector<std::uint8_t> in_;
  std::vector<std::uint8_t> message_;  // a fragmented message being assembled
};

}  // namespace hog
