#include "platform/host/ws_server.hpp"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstring>
#include <map>
#include <random>
#include <string_view>

namespace hog {

namespace {

constexpr std::size_t kMaxHandshake = 16384;
constexpr std::size_t kReadPerPoll = 256 * 1024;

std::string lower(std::string_view s) {
  std::string out(s);
  for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return out;
}

std::string_view trim(std::string_view s) {
  while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
  while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.remove_suffix(1);
  return s;
}

bool same(std::string_view a, std::string_view b) {
  // Constant time for equal lengths, so the token cannot be found a byte at a time.
  if (a.size() != b.size()) return false;
  unsigned char diff = 0;
  for (std::size_t i = 0; i < a.size(); ++i) diff |= static_cast<unsigned char>(a[i] ^ b[i]);
  return diff == 0;
}

std::string random_token() {
  std::random_device rd;  // /dev/urandom on Linux and macOS
  static const char* kHex = "0123456789abcdef";
  std::string t;
  for (int i = 0; i < 4; ++i) {  // 128 bits
    std::uint32_t v = rd();
    for (int k = 0; k < 4; ++k, v >>= 8) {
      t += kHex[(v >> 4) & 15];
      t += kHex[v & 15];
    }
  }
  return t;
}

// The value of `key` in the query of a request path ("/?t=abc&x=1"), if present.
std::string_view query_value(std::string_view path, std::string_view key) {
  const auto q = path.find('?');
  if (q == std::string_view::npos) return {};
  std::string_view rest = path.substr(q + 1);
  while (!rest.empty()) {
    const auto amp = rest.find('&');
    const std::string_view pair = rest.substr(0, amp);
    const auto eq = pair.find('=');
    if (eq != std::string_view::npos && pair.substr(0, eq) == key) return pair.substr(eq + 1);
    if (amp == std::string_view::npos) break;
    rest.remove_prefix(amp + 1);
  }
  return {};
}

// A page on this computer: no Origin (not a browser), a file:// page (Origin "null" or
// "file://"), or a page served from localhost or 127.0.0.1 on any port.
bool local_origin(std::string_view origin) {
  if (origin.empty() || origin == "null" || origin == "file://") return true;
  for (std::string_view scheme : {"http://", "https://"}) {
    if (origin.substr(0, scheme.size()) != scheme) continue;
    std::string_view host = origin.substr(scheme.size());
    const auto colon = host.find(':');
    if (colon != std::string_view::npos) {
      const std::string_view port = host.substr(colon + 1);
      if (port.empty() || !std::all_of(port.begin(), port.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        return false;
      }
      host = host.substr(0, colon);
    }
    return host == "localhost" || host == "127.0.0.1";
  }
  return false;
}

void set_nonblocking(int fd) {
  const int flags = ::fcntl(fd, F_GETFL, 0);
  if (flags >= 0) ::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

}  // namespace

WsServer::~WsServer() {
  for (const Pending& p : pending_) ::close(p.fd);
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
  if (::listen(listen_fd_, 16) != 0) return false;
  set_nonblocking(listen_fd_);
  socklen_t len = sizeof addr;
  ::getsockname(listen_fd_, reinterpret_cast<sockaddr*>(&addr), &len);
  port_ = ntohs(addr.sin_port);
  token_ = random_token();
  return true;
}

std::string WsServer::url() const {
  return "ws://127.0.0.1:" + std::to_string(port_) + "/?t=" + token_;
}

void WsServer::drop_client(std::vector<Event>& events) {
  if (client_ < 0) return;
  ::close(client_);
  client_ = -1;
  in_.clear();
  message_.clear();
  in_message_ = false;
  out_.clear();
  out_at_ = 0;
  ping_sent_ = false;
  if (open_) events.push_back({Event::kClosed, {}});
  open_ = false;
}

void WsServer::refuse(const char* status, std::vector<Event>& events) {
  const std::string reply = std::string("HTTP/1.1 ") + status + "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
  out_.insert(out_.end(), reply.begin(), reply.end());
  flush();
  drop_client(events);
}

void WsServer::fail(std::uint16_t code, std::vector<Event>& events) {
  const std::uint8_t body[2] = {static_cast<std::uint8_t>(code >> 8), static_cast<std::uint8_t>(code)};
  queue_frame(0x8, body);
  drop_client(events);
}

bool WsServer::flush() {
  while (client_ >= 0 && out_at_ < out_.size()) {
    const ssize_t w = ::send(client_, out_.data() + out_at_, out_.size() - out_at_, MSG_NOSIGNAL | MSG_DONTWAIT);
    if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) break;
    if (w <= 0) return false;
    out_at_ += static_cast<std::size_t>(w);
  }
  if (out_at_ == out_.size()) {
    out_.clear();
    out_at_ = 0;
  } else if (out_at_ >= 64 * 1024) {
    out_.erase(out_.begin(), out_.begin() + static_cast<std::ptrdiff_t>(out_at_));
    out_at_ = 0;
  }
  return true;
}

std::vector<WsServer::Event> WsServer::poll(int timeout_ms) {
  using std::chrono::duration_cast;
  using std::chrono::milliseconds;
  std::vector<Event> events;
  if (dropped_) {
    dropped_ = false;
    events.push_back({Event::kClosed, {}});
    return events;
  }
  const auto now = std::chrono::steady_clock::now();
  // Connections that never finished their handshake make way for the next ones.
  std::erase_if(pending_, [&](const Pending& p) {
    if (now - p.at < handshake_timeout_) return false;
    ::close(p.fd);
    return true;
  });
  if (open_) {
    if (ping_sent_ && now - ping_at_ >= keepalive_) {
      drop_client(events);  // did not answer the ping: gone without closing
      return events;
    }
    if (!ping_sent_ && now - heard_at_ >= keepalive_) {
      if (!queue_frame(0x9, {})) {
        drop_client(events);
        return events;
      }
      ping_sent_ = true;
      ping_at_ = now;
    }
  }
  auto until = [&](std::chrono::steady_clock::time_point when) {
    const auto left = std::max<long long>(0, duration_cast<milliseconds>(when - now).count());
    if (timeout_ms < 0 || left < timeout_ms) timeout_ms = static_cast<int>(left);
  };
  for (const Pending& p : pending_) until(p.at + handshake_timeout_);
  if (open_) until((ping_sent_ ? ping_at_ : heard_at_) + keepalive_);

  std::vector<pollfd> fds;
  fds.push_back({listen_fd_, POLLIN, 0});
  if (client_ >= 0) {
    fds.push_back({client_, static_cast<short>(POLLIN | (queued() > 0 ? POLLOUT : 0)), 0});
  }
  for (const Pending& p : pending_) fds.push_back({p.fd, POLLIN, 0});
  if (listen_fd_ < 0 || ::poll(fds.data(), fds.size(), timeout_ms) <= 0) return events;

  std::size_t i = 1;
  if (client_ >= 0) serve_client(fds[i++].revents, events);
  // Pending connections with something to read, by descriptor: reading one can promote it.
  std::vector<int> ready;
  for (; i < fds.size(); ++i) {
    if (fds[i].revents & (POLLIN | POLLHUP | POLLERR)) ready.push_back(fds[i].fd);
  }
  for (const int fd : ready) {
    const auto it = std::find_if(pending_.begin(), pending_.end(), [&](const Pending& p) { return p.fd == fd; });
    if (it != pending_.end()) read_pending(*it, events);
  }
  if (fds[0].revents & POLLIN) accept_new();
  return events;
}

void WsServer::accept_new() {
  for (;;) {
    const int fd = ::accept(listen_fd_, nullptr, nullptr);
    if (fd < 0) return;
    set_nonblocking(fd);
    if (pending_.size() >= kMaxPending) {
      ::close(pending_.front().fd);
      pending_.erase(pending_.begin());
    }
    pending_.push_back({fd, {}, std::chrono::steady_clock::now()});
  }
}

bool WsServer::read_pending(Pending& p, std::vector<Event>& events) {
  const int fd = p.fd;
  auto remove = [&] {
    std::erase_if(pending_, [&](const Pending& q) { return q.fd == fd; });
  };
  std::uint8_t buf[4096];
  for (;;) {
    const ssize_t n = ::recv(fd, buf, sizeof buf, MSG_DONTWAIT);
    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) break;
    if (n <= 0) {
      ::close(fd);
      remove();
      return false;
    }
    p.in.insert(p.in.end(), buf, buf + n);
    if (p.in.size() > kMaxHandshake) break;
  }
  const std::string_view text(reinterpret_cast<const char*>(p.in.data()), p.in.size());
  if (text.find("\r\n\r\n") == std::string_view::npos && p.in.size() <= kMaxHandshake) return true;
  if (open_ || client_ >= 0) {
    // One client at a time: say so rather than leave the page waiting.
    static constexpr char kBusy[] =
        "HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
    (void)::send(fd, kBusy, sizeof kBusy - 1, MSG_NOSIGNAL | MSG_DONTWAIT);
    ::close(fd);
    remove();
    return false;
  }
  client_ = fd;
  in_ = std::move(p.in);
  remove();
  if (handshake(events)) {
    heard_at_ = std::chrono::steady_clock::now();
    read_frames(events);  // anything sent right after the handshake
  }
  return false;
}

void WsServer::serve_client(short revents, std::vector<Event>& events) {
  if ((revents & POLLOUT) && !flush()) {
    drop_client(events);
    return;
  }
  if (!(revents & (POLLIN | POLLHUP | POLLERR))) return;
  std::uint8_t buf[8192];
  std::size_t got = 0;
  while (client_ >= 0 && got < kReadPerPoll) {
    const ssize_t n = ::recv(client_, buf, sizeof buf, MSG_DONTWAIT);
    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) break;
    if (n <= 0) {
      drop_client(events);
      return;
    }
    got += static_cast<std::size_t>(n);
    heard_at_ = std::chrono::steady_clock::now();
    ping_sent_ = false;
    in_.insert(in_.end(), buf, buf + n);
    read_frames(events);
  }
}

bool WsServer::handshake(std::vector<Event>& events) {
  const std::string_view text(reinterpret_cast<const char*>(in_.data()), in_.size());
  const auto end = text.find("\r\n\r\n");
  if (end == std::string_view::npos) {
    if (in_.size() > kMaxHandshake) refuse("431 Request Header Fields Too Large", events);
    return false;
  }
  const std::string_view head = text.substr(0, end);
  const auto line_end = head.find("\r\n");
  const std::string_view request = head.substr(0, line_end);
  // GET <path> HTTP/1.1
  if (request.substr(0, 4) != "GET " || request.size() < 13 ||
      request.substr(request.size() - 9) != " HTTP/1.1") {
    refuse("400 Bad Request", events);
    return false;
  }
  const std::string_view path = request.substr(4, request.size() - 13);
  std::map<std::string, std::string_view> headers;
  if (line_end != std::string_view::npos) {
    std::string_view rest = head.substr(line_end + 2);
    while (!rest.empty()) {
      const auto e = rest.find("\r\n");
      const std::string_view line = rest.substr(0, e);
      const auto colon = line.find(':');
      if (colon != std::string_view::npos) headers[lower(trim(line.substr(0, colon)))] = trim(line.substr(colon + 1));
      if (e == std::string_view::npos) break;
      rest.remove_prefix(e + 2);
    }
  }
  auto header = [&](const char* name) {
    const auto it = headers.find(name);
    return it == headers.end() ? std::string_view() : it->second;
  };
  const std::string_view key = header("sec-websocket-key");
  if (key.empty() || lower(header("upgrade")).find("websocket") == std::string::npos ||
      lower(header("connection")).find("upgrade") == std::string::npos ||
      header("sec-websocket-version") != "13") {
    refuse("400 Bad Request", events);
    return false;
  }
  // The token from url(), a Host naming this loopback port (so a site that points its own name
  // at 127.0.0.1 is refused), and a page on this computer.
  const std::string port = std::to_string(port_);
  const std::string host = lower(header("host"));
  const bool host_ok = host == "127.0.0.1:" + port || host == "localhost:" + port;
  const auto origin = headers.find("origin");
  const bool origin_ok = origin == headers.end() || local_origin(lower(origin->second));
  if (!same(query_value(path, "t"), token_) || !host_ok || !origin_ok) {
    refuse("403 Forbidden", events);
    return false;
  }
  const std::string reply = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                            "Sec-WebSocket-Accept: " + websocket_accept(std::string(key)) + "\r\n\r\n";
  in_.erase(in_.begin(), in_.begin() + static_cast<std::ptrdiff_t>(end + 4));
  out_.insert(out_.end(), reply.begin(), reply.end());
  if (!flush()) {
    drop_client(events);
    return false;
  }
  open_ = true;
  events.push_back({Event::kConnected, {}});
  return true;
}

void WsServer::read_frames(std::vector<Event>& events) {
  while (client_ >= 0) {
    if (in_.size() < 2) return;
    const bool fin = in_[0] & 0x80;
    const std::uint8_t opcode = in_[0] & 0x0F;
    const bool masked = in_[1] & 0x80;
    const bool control = opcode & 0x08;
    // RFC 6455 5.2 and 5.5: no extensions were agreed, so RSV bits must be 0; a client must
    // mask; control frames are whole and at most 125 bytes.
    if ((in_[0] & 0x70) != 0 || !masked) return fail(1002, events);
    if (control ? (opcode > 0xA || !fin) : opcode > 0x2) return fail(1002, events);
    std::uint64_t len = in_[1] & 0x7F;
    std::size_t pos = 2;
    if (control && len > 125) return fail(1002, events);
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
    if (!control) {
      if ((opcode == 0) != in_message_) return fail(1002, events);  // continuation without a start, or a new message inside one
      if (len > kMaxMessage || message_.size() + len > kMaxMessage) return fail(1009, events);
    }
    if (in_.size() < pos + 4 + len) return;
    std::uint8_t mask[4];
    std::memcpy(mask, in_.data() + pos, 4);
    pos += 4;
    std::vector<std::uint8_t> payload(in_.begin() + static_cast<std::ptrdiff_t>(pos),
                                      in_.begin() + static_cast<std::ptrdiff_t>(pos + len));
    for (std::size_t i = 0; i < payload.size(); ++i) payload[i] ^= mask[i % 4];
    in_.erase(in_.begin(), in_.begin() + static_cast<std::ptrdiff_t>(pos + len));
    switch (opcode) {
      case 0x0:  // continuation
      case 0x1:  // text: assembled for the size check, then ignored
      case 0x2:  // binary
        if (opcode != 0) {
          in_message_ = true;
          message_binary_ = opcode == 0x2;
        }
        message_.insert(message_.end(), payload.begin(), payload.end());
        if (fin) {
          if (message_binary_) events.push_back({Event::kMessage, std::move(message_)});
          message_.clear();
          in_message_ = false;
        }
        break;
      case 0x8: {  // close: answer with the same code, then hang up
        if (payload.size() == 1) return fail(1002, events);
        if (payload.size() >= 2) {
          // RFC 6455 7.4: codes a peer may send. Anything else is a protocol error.
          const int code = payload[0] << 8 | payload[1];
          const bool valid = (code >= 1000 && code <= 1003) || (code >= 1007 && code <= 1011) ||
                             (code >= 3000 && code <= 4999);
          if (!valid) return fail(1002, events);
        }
        queue_frame(0x8, std::span(payload).first(std::min<std::size_t>(payload.size(), 2)));
        drop_client(events);
        return;
      }
      case 0x9:  // ping
        if (!queue_frame(0xA, payload)) {
          drop_client(events);
          return;
        }
        break;
      case 0xA:  // pong
        break;
      default:  // reserved control opcodes
        return fail(1002, events);
    }
  }
}

bool WsServer::queue_frame(std::uint8_t opcode, std::span<const std::uint8_t> data) {
  if (client_ < 0) return false;
  std::uint8_t head[10] = {static_cast<std::uint8_t>(0x80 | opcode)};
  std::size_t n = 2;
  if (data.size() < 126) {
    head[1] = static_cast<std::uint8_t>(data.size());
  } else if (data.size() <= 0xFFFF) {
    head[1] = 126;
    head[2] = static_cast<std::uint8_t>(data.size() >> 8);
    head[3] = static_cast<std::uint8_t>(data.size());
    n = 4;
  } else {
    head[1] = 127;
    for (int i = 0; i < 8; ++i) head[2 + i] = static_cast<std::uint8_t>(static_cast<std::uint64_t>(data.size()) >> (8 * (7 - i)));
    n = 10;
  }
  if (queued() + n + data.size() > kMaxQueued) return false;  // the client stopped reading
  out_.insert(out_.end(), head, head + n);
  out_.insert(out_.end(), data.begin(), data.end());
  return flush();
}

bool WsServer::send(std::span<const std::uint8_t> data) {
  if (!open_ || client_ < 0) return false;
  if (queue_frame(0x2, data)) return true;
  // Dropped: poll() reports it as closed.
  std::vector<Event> ignored;
  drop_client(ignored);
  dropped_ = true;
  return false;
}

}  // namespace hog
