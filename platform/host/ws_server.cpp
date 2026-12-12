#include "platform/host/ws_server.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cstring>

namespace hog {

namespace {

bool write_all(int fd, const std::uint8_t* p, std::size_t n) {
  while (n > 0) {
    const ssize_t w = ::send(fd, p, n, MSG_NOSIGNAL);
    if (w <= 0) return false;
    p += w;
    n -= static_cast<std::size_t>(w);
  }
  return true;
}

std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

}  // namespace

WsServer::~WsServer() {
  if (client_ >= 0) ::close(client_);
  if (listen_fd_ >= 0) ::close(listen_fd_);
}

bool WsServer::listen(std::uint16_t port) {
  listen_fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
  if (listen_fd_ < 0) return false;
  const int one = 1;
  ::setsockopt(listen_fd_, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  addr.sin_port = htons(port);
  if (::bind(listen_fd_, reinterpret_cast<sockaddr*>(&addr), sizeof addr) != 0) return false;
  if (::listen(listen_fd_, 1) != 0) return false;
  socklen_t len = sizeof addr;
  ::getsockname(listen_fd_, reinterpret_cast<sockaddr*>(&addr), &len);
  port_ = ntohs(addr.sin_port);
  return true;
}

void WsServer::drop_client(std::vector<Event>& events) {
  if (client_ < 0) return;
  ::close(client_);
  client_ = -1;
  in_.clear();
  message_.clear();
  if (open_) events.push_back({Event::kClosed, {}});
  open_ = false;
}

std::vector<WsServer::Event> WsServer::poll(int timeout_ms) {
  std::vector<Event> events;
  pollfd fd{};
  fd.fd = client_ >= 0 ? client_ : listen_fd_;
  fd.events = POLLIN;
  if (fd.fd < 0 || ::poll(&fd, 1, timeout_ms) <= 0) return events;
  if (client_ < 0) {
    client_ = ::accept(listen_fd_, nullptr, nullptr);
    return events;
  }
  std::uint8_t buf[8192];
  const ssize_t n = ::recv(client_, buf, sizeof buf, 0);
  if (n <= 0) {
    drop_client(events);
    return events;
  }
  in_.insert(in_.end(), buf, buf + n);
  if (!open_ && !handshake(events)) return events;
  read_frames(events);
  return events;
}

bool WsServer::handshake(std::vector<Event>& events) {
  const std::string text(in_.begin(), in_.end());
  const auto end = text.find("\r\n\r\n");
  if (end == std::string::npos) {
    if (in_.size() > 16384) drop_client(events);
    return false;
  }
  const std::string head = lower(text.substr(0, end));
  const auto at = head.find("\r\nsec-websocket-key:");
  if (at == std::string::npos) {
    static const char kBad[] = "HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\n\r\n";
    write_all(client_, reinterpret_cast<const std::uint8_t*>(kBad), sizeof kBad - 1);
    drop_client(events);
    return false;
  }
  // The key is case-sensitive: take it from the original text.
  std::size_t v = at + std::strlen("\r\nsec-websocket-key:");
  std::size_t e = text.find("\r\n", v);
  std::string key = text.substr(v, e - v);
  key.erase(0, key.find_first_not_of(' '));
  key.erase(key.find_last_not_of(' ') + 1);
  const std::string reply = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                            "Sec-WebSocket-Accept: " + websocket_accept(key) + "\r\n\r\n";
  if (!write_all(client_, reinterpret_cast<const std::uint8_t*>(reply.data()), reply.size())) {
    drop_client(events);
    return false;
  }
  in_.erase(in_.begin(), in_.begin() + static_cast<std::ptrdiff_t>(end + 4));
  open_ = true;
  events.push_back({Event::kConnected, {}});
  return true;
}

void WsServer::read_frames(std::vector<Event>& events) {
  for (;;) {
    if (in_.size() < 2) return;
    const bool fin = in_[0] & 0x80;
    const std::uint8_t opcode = in_[0] & 0x0F;
    const bool masked = in_[1] & 0x80;
    std::uint64_t len = in_[1] & 0x7F;
    std::size_t pos = 2;
    if (len == 126) {
      if (in_.size() < 4) return;
      len = static_cast<std::uint64_t>(in_[2]) << 8 | in_[3];
      pos = 4;
    } else if (len == 127) {
      if (in_.size() < 10) return;
      len = 0;
      for (int i = 0; i < 8; ++i) len = len << 8 | in_[2 + i];
      pos = 10;
    }
    if (len > (16u << 20)) {
      drop_client(events);
      return;
    }
    std::uint8_t mask[4] = {0, 0, 0, 0};
    if (masked) {
      if (in_.size() < pos + 4) return;
      std::memcpy(mask, in_.data() + pos, 4);
      pos += 4;
    }
    if (in_.size() < pos + len) return;
    std::vector<std::uint8_t> payload(in_.begin() + static_cast<std::ptrdiff_t>(pos),
                                      in_.begin() + static_cast<std::ptrdiff_t>(pos + len));
    for (std::size_t i = 0; i < payload.size(); ++i) payload[i] ^= mask[i % 4];
    in_.erase(in_.begin(), in_.begin() + static_cast<std::ptrdiff_t>(pos + len));
    switch (opcode) {
      case 0x0:  // continuation
      case 0x2:  // binary
        message_.insert(message_.end(), payload.begin(), payload.end());
        if (fin) {
          events.push_back({Event::kMessage, std::move(message_)});
          message_.clear();
        }
        break;
      case 0x8:  // close
        send_frame(0x8, {});
        drop_client(events);
        return;
      case 0x9:  // ping
        send_frame(0xA, payload);
        break;
      default:  // text and pong: not used
        break;
    }
  }
}

bool WsServer::send_frame(std::uint8_t opcode, std::span<const std::uint8_t> data) {
  if (client_ < 0) return false;
  std::vector<std::uint8_t> f{static_cast<std::uint8_t>(0x80 | opcode)};
  if (data.size() < 126) {
    f.push_back(static_cast<std::uint8_t>(data.size()));
  } else if (data.size() <= 0xFFFF) {
    f.push_back(126);
    f.push_back(static_cast<std::uint8_t>(data.size() >> 8));
    f.push_back(static_cast<std::uint8_t>(data.size()));
  } else {
    f.push_back(127);
    for (int i = 7; i >= 0; --i) f.push_back(static_cast<std::uint8_t>(static_cast<std::uint64_t>(data.size()) >> (8 * i)));
  }
  f.insert(f.end(), data.begin(), data.end());
  return write_all(client_, f.data(), f.size());
}

bool WsServer::send(std::span<const std::uint8_t> data) {
  return open_ && send_frame(0x2, data);
}

}  // namespace hog
