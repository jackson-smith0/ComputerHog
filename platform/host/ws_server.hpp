#pragma once

#include <chrono>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "platform/host/sha1.hpp"

namespace hog {

// A one-client WebSocket server on 127.0.0.1, for the simulator's phone bridge. Binary messages
// only; answers pings, ignores text. Plain POSIX sockets, no dependencies.
//
// Any web page the rider has open can try ws://127.0.0.1:PORT, so a client must know the
// random token in url() and send a loopback Host. The Origin check (none, file://, "null", or a
// localhost address) turns away ordinary pages from other sites, but a sandboxed frame on any
// site also sends "null", so the token is what keeps other pages out: it must stay secret.
// The socket never blocks: what the client has not read yet waits in a queue, and a client that
// lets it grow past kMaxQueued is dropped. Up to kMaxPending connections may be part way through
// their handshake at once; while a client is connected, others are answered 503. A connected
// client is pinged when it has been quiet for the keepalive time and dropped if it does not
// answer within the same time again.
class WsServer {
 public:
  struct Event {
    enum Kind { kConnected, kMessage, kClosed } kind;
    std::vector<std::uint8_t> data;
  };

  // The largest message accepted: the bridge's largest is one BLE frame plus a channel byte.
  static constexpr std::size_t kMaxMessage = 64 * 1024;
  // The most bytes waiting for a client that is not reading.
  static constexpr std::size_t kMaxQueued = 4 * 1024 * 1024;
  // The most connections still sending their handshake; a new one past this replaces the oldest.
  static constexpr std::size_t kMaxPending = 8;

  WsServer() = default;
  ~WsServer();
  WsServer(const WsServer&) = delete;
  WsServer& operator=(const WsServer&) = delete;

  // Port 0 picks a free one; port() then says which. Makes a new random token.
  bool listen(std::uint16_t port);
  std::uint16_t port() const { return port_; }
  const std::string& token() const { return token_; }
  // Where a client connects: ws://127.0.0.1:PORT/?t=TOKEN
  std::string url() const;
  bool has_client() const { return client_ >= 0 && open_; }
  // A connection that has not finished its handshake by then is dropped.
  void set_handshake_timeout(std::chrono::milliseconds t) { handshake_timeout_ = t; }
  void set_keepalive(std::chrono::milliseconds t) { keepalive_ = t; }
  // Waits up to `timeout_ms` for something to happen and returns what did.
  std::vector<Event> poll(int timeout_ms);
  // Queues one binary message for the client. False without a client, or if the client was
  // dropped for not reading.
  bool send(std::span<const std::uint8_t> data);
  // Bytes queued for the client and not yet written to the socket.
  std::size_t queued() const { return out_.size() - out_at_; }

 private:
  struct Pending {
    int fd;
    std::vector<std::uint8_t> in;
    std::chrono::steady_clock::time_point at;
  };
  void accept_new();
  // Reads a connection still sending its handshake. False once it has left pending_.
  bool read_pending(Pending& p, std::vector<Event>& events);
  void serve_client(short revents, std::vector<Event>& events);
  void drop_client(std::vector<Event>& events);
  void refuse(const char* status, std::vector<Event>& events);
  bool handshake(std::vector<Event>& events);
  void read_frames(std::vector<Event>& events);
  // Sends a close frame with `code` and drops the client.
  void fail(std::uint16_t code, std::vector<Event>& events);
  bool queue_frame(std::uint8_t opcode, std::span<const std::uint8_t> data);
  bool flush();

  int listen_fd_ = -1;
  int client_ = -1;
  bool open_ = false;  // handshake done
  bool dropped_ = false;  // the client was dropped outside poll(); poll reports it
  std::uint16_t port_ = 0;
  std::string token_;
  std::chrono::milliseconds handshake_timeout_{3000};
  std::chrono::milliseconds keepalive_{20000};
  std::vector<Pending> pending_;
  std::chrono::steady_clock::time_point heard_at_;  // last bytes from the client
  std::chrono::steady_clock::time_point ping_at_;
  bool ping_sent_ = false;
  std::vector<std::uint8_t> in_;
  std::vector<std::uint8_t> message_;  // a fragmented message being assembled
  bool in_message_ = false;
  bool message_binary_ = false;
  std::vector<std::uint8_t> out_;
  std::size_t out_at_ = 0;  // bytes of out_ already written
};

}  // namespace hog
