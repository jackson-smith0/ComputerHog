#include <doctest/doctest.h>

#include <string>

#include "platform/host/sha1.hpp"
#include "platform/host/ws_server.hpp"

using namespace hog;

namespace {

std::string hex(const std::array<std::uint8_t, 20>& d) {
  static const char* k = "0123456789abcdef";
  std::string s;
  for (auto b : d) {
    s += k[b >> 4];
    s += k[b & 15];
  }
  return s;
}

std::array<std::uint8_t, 20> sha1_of(const std::string& s) {
  return sha1(std::span(reinterpret_cast<const std::uint8_t*>(s.data()), s.size()));
}

}  // namespace

TEST_CASE("sha1: known answers") {
  CHECK(hex(sha1_of("")) == "da39a3ee5e6b4b0d3255bfef95601890afd80709");
  CHECK(hex(sha1_of("abc")) == "a9993e364706816aba3e25717850c26c9cd0d89d");
  CHECK(hex(sha1_of("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq")) ==
        "84983e441c3bd26ebaae4aa1f95129e5e54670f1");
  CHECK(hex(sha1_of(std::string(1000000, 'a'))) == "34aa973cd4c4daa4f61eeb2bdbad27316534016f");
}

TEST_CASE("base64: padding") {
  auto b64 = [](const std::string& s) {
    return base64(std::span(reinterpret_cast<const std::uint8_t*>(s.data()), s.size()));
  };
  CHECK(b64("") == "");
  CHECK(b64("f") == "Zg==");
  CHECK(b64("fo") == "Zm8=");
  CHECK(b64("foo") == "Zm9v");
  CHECK(b64("foobar") == "Zm9vYmFy");
}

TEST_CASE("websocket: accept key from RFC 6455") {
  CHECK(websocket_accept("dGhlIHNhbXBsZSBub25jZQ==") == "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=");
}

// ---- WsServer, driven by a plain socket client on the same thread ----

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <chrono>
#include <memory>

#include "tests/alloc_counter.hpp"

namespace {

using Bytes = std::vector<std::uint8_t>;

struct Client {
  int fd = -1;
  explicit Client(std::uint16_t port) {
    fd = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    a.sin_port = htons(port);
    REQUIRE(::connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0);
    ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
  }
  ~Client() { close(); }
  void close() {
    if (fd >= 0) ::close(fd);
    fd = -1;
  }
  void write(const Bytes& b) {
    std::size_t at = 0;
    while (at < b.size()) {
      const ssize_t n = ::send(fd, b.data() + at, b.size() - at, MSG_NOSIGNAL);
      if (n > 0) at += static_cast<std::size_t>(n);
      else break;
    }
  }
  void write(const std::string& s) { write(Bytes(s.begin(), s.end())); }
  // What has arrived so far; `closed` once the server hung up.
  Bytes read(bool* closed = nullptr) {
    Bytes out;
    std::uint8_t buf[8192];
    for (;;) {
      const ssize_t n = ::recv(fd, buf, sizeof buf, 0);
      if (n > 0) {
        out.insert(out.end(), buf, buf + n);
        continue;
      }
      if (n == 0 && closed) *closed = true;
      break;
    }
    return out;
  }
};

std::string request(const WsServer& s, const std::string& path, const std::string& extra = "",
                    const std::string& host = "") {
  return "GET " + path + " HTTP/1.1\r\nHost: " + (host.empty() ? "127.0.0.1:" + std::to_string(s.port()) : host) +
         "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
         "Sec-WebSocket-Version: 13\r\n" + extra + "\r\n";
}

std::string good_path(const WsServer& s) { return "/?t=" + s.token(); }

// A client frame: masked unless `masked` is false.
Bytes frame(std::uint8_t first, const Bytes& payload, bool masked = true) {
  Bytes f{first};
  const std::uint8_t m = masked ? 0x80 : 0;
  if (payload.size() < 126) {
    f.push_back(static_cast<std::uint8_t>(m | payload.size()));
  } else if (payload.size() <= 0xFFFF) {
    f.push_back(m | 126);
    f.push_back(static_cast<std::uint8_t>(payload.size() >> 8));
    f.push_back(static_cast<std::uint8_t>(payload.size()));
  } else {
    f.push_back(m | 127);
    for (int i = 7; i >= 0; --i) f.push_back(static_cast<std::uint8_t>(static_cast<std::uint64_t>(payload.size()) >> (8 * i)));
  }
  const std::uint8_t key[4] = {1, 2, 3, 4};
  if (masked) f.insert(f.end(), key, key + 4);
  for (std::size_t i = 0; i < payload.size(); ++i) f.push_back(masked ? payload[i] ^ key[i % 4] : payload[i]);
  return f;
}

// Polls the server for a while, collecting events.
std::vector<WsServer::Event> pump(WsServer& s, int rounds = 20) {
  std::vector<WsServer::Event> all;
  for (int i = 0; i < rounds; ++i) {
    for (auto& e : s.poll(5)) all.push_back(std::move(e));
  }
  return all;
}

bool has(const std::vector<WsServer::Event>& ev, WsServer::Event::Kind k) {
  return std::any_of(ev.begin(), ev.end(), [&](const WsServer::Event& e) { return e.kind == k; });
}

std::string text_of(const Bytes& b) { return std::string(b.begin(), b.end()); }

// A connected client, handshake done.
void open(WsServer& s, Client& c) {
  c.write(request(s, good_path(s)));
  const auto ev = pump(s);
  REQUIRE(has(ev, WsServer::Event::kConnected));
  REQUIRE(text_of(c.read()).rfind("HTTP/1.1 101", 0) == 0);
}

}  // namespace

TEST_CASE("ws server: url carries a random token, and a client with it gets messages through") {
  WsServer s;
  REQUIRE(s.listen(0));
  CHECK(s.token().size() == 32);
  CHECK(s.url() == "ws://127.0.0.1:" + std::to_string(s.port()) + "/?t=" + s.token());
  WsServer other;
  REQUIRE(other.listen(0));
  CHECK(other.token() != s.token());

  Client c(s.port());
  c.write(request(s, good_path(s), "Origin: null\r\n"));
  auto ev = pump(s);
  REQUIRE(has(ev, WsServer::Event::kConnected));
  CHECK(text_of(c.read()).find("Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=") != std::string::npos);
  c.write(frame(0x82, {7, 8, 9}));
  ev = pump(s);
  REQUIRE(ev.size() == 1);
  CHECK(ev[0].kind == WsServer::Event::kMessage);
  CHECK(ev[0].data == Bytes{7, 8, 9});
  CHECK(s.send(Bytes{1, 2}));
  CHECK(c.read() == Bytes{0x82, 2, 1, 2});
}

TEST_CASE("ws server: a page without the token, from another site, or another host is refused") {
  struct Case {
    const char* what;
    std::string path, extra, host;
  };
  WsServer s;
  REQUIRE(s.listen(0));
  const std::string port = std::to_string(s.port());
  const std::vector<Case> cases = {
      {"no token", "/", "", ""},
      {"wrong token", "/?t=" + std::string(32, '0'), "", ""},
      {"token too short", "/?t=" + s.token().substr(0, 31), "", ""},
      {"another site", good_path(s), "Origin: https://evil.example\r\n", ""},
      {"localhost lookalike", good_path(s), "Origin: https://localhost.evil.example\r\n", ""},
      {"the Pages site", good_path(s), "Origin: https://jackson-smith0.github.io\r\n", ""},
      {"a name pointed at 127.0.0.1", good_path(s), "", "evil.example:" + port},
  };
  for (const Case& k : cases) {
    CAPTURE(k.what);
    Client c(s.port());
    c.write(request(s, k.path, k.extra, k.host));
    const auto ev = pump(s);
    CHECK_FALSE(has(ev, WsServer::Event::kConnected));
    bool closed = false;
    const std::string reply = text_of(c.read(&closed));
    CHECK(reply.rfind("HTTP/1.1 403", 0) == 0);
    CHECK(closed);
  }
  // Pages on this computer are let in.
  for (const char* origin : {"null", "file://", "http://localhost:8000", "http://127.0.0.1:5500", "https://localhost"}) {
    CAPTURE(origin);
    Client c(s.port());
    c.write(request(s, good_path(s), std::string("Origin: ") + origin + "\r\n", "localhost:" + port));
    const auto ev = pump(s);
    CHECK(has(ev, WsServer::Event::kConnected));
    c.close();
    pump(s);
  }
  // Not a WebSocket request.
  Client c(s.port());
  c.write("GET " + good_path(s) + " HTTP/1.1\r\nHost: 127.0.0.1:" + port + "\r\n\r\n");
  pump(s);
  CHECK(text_of(c.read()).rfind("HTTP/1.1 400", 0) == 0);
}

TEST_CASE("ws server: frames that break RFC 6455 drop the client") {
  const std::vector<std::pair<const char*, Bytes>> bad = {
      {"unmasked", frame(0x82, {1, 2, 3}, false)},
      {"continuation with no message", frame(0x80, {1})},
      {"new message inside a fragmented one", [] { Bytes b = frame(0x02, {1}); Bytes n = frame(0x82, {2}); b.insert(b.end(), n.begin(), n.end()); return b; }()},
      {"fragmented ping", frame(0x09, {1})},
      {"ping over 125 bytes", frame(0x89, Bytes(126, 0))},
      {"reserved opcode", frame(0x83, {1})},
      {"reserved control opcode", frame(0x8B, {})},
      {"RSV bit", frame(0xC2, {1})},
  };
  for (const auto& [what, bytes] : bad) {
    CAPTURE(what);
    WsServer s;
    REQUIRE(s.listen(0));
    Client c(s.port());
    open(s, c);
    c.write(bytes);
    const auto ev = pump(s);
    CHECK(has(ev, WsServer::Event::kClosed));
    CHECK_FALSE(has(ev, WsServer::Event::kMessage));
    CHECK_FALSE(s.has_client());
  }
}

TEST_CASE("ws server: messages are capped as a whole, not per fragment") {
  WsServer s;
  REQUIRE(s.listen(0));
  Client c(s.port());
  open(s, c);
  // Fragments of 8 KiB that never end: dropped once the message passes 64 KiB, and memory stays small.
  alloc::reset_peak();
  const std::size_t before = alloc::live();
  c.write(frame(0x02, Bytes(8192, 1)));
  bool closed = false;
  for (int i = 0; i < 20 && s.has_client(); ++i) {
    c.write(frame(0x00, Bytes(8192, 1)));
    for (const auto& e : pump(s, 2)) closed = closed || e.kind == WsServer::Event::kClosed;
  }
  CHECK(closed);
  CHECK(alloc::peak() - before < 512 * 1024);
  // One whole message at the cap is fine.
  Client d(s.port());
  open(s, d);
  Bytes big(WsServer::kMaxMessage - 1, 5);
  big.insert(big.begin(), 0x00);
  d.write(frame(0x82, big));
  const auto ev = pump(s, 50);
  REQUIRE(has(ev, WsServer::Event::kMessage));
  // A single frame announcing more than the cap is refused before it is read.
  d.write(frame(0x82, Bytes(WsServer::kMaxMessage + 1, 0)));
  CHECK(has(pump(s, 50), WsServer::Event::kClosed));
}

TEST_CASE("ws server: a client that stops reading never blocks the server, and is dropped") {
  WsServer s;
  REQUIRE(s.listen(0));
  Client c(s.port());
  open(s, c);
  const Bytes msg(32 * 1024, 0x42);
  const auto start = std::chrono::steady_clock::now();
  bool refused = false;
  for (int i = 0; i < 1000 && !refused; ++i) {
    refused = !s.send(msg);
    if (!refused) s.poll(0);
  }
  const auto took = std::chrono::steady_clock::now() - start;
  CHECK(refused);  // the queue filled
  CHECK(took < std::chrono::seconds(5));
  CHECK(has(pump(s, 2), WsServer::Event::kClosed));
  CHECK_FALSE(s.has_client());
  // Pings answered into a full socket do not hang poll() either.
  Client d(s.port());
  open(s, d);
  Bytes pings;
  for (int i = 0; i < 2000; ++i) {
    const Bytes p = frame(0x89, Bytes(125, 1));
    pings.insert(pings.end(), p.begin(), p.end());
  }
  const auto t2 = std::chrono::steady_clock::now();
  d.write(pings);
  pump(s, 100);
  CHECK(std::chrono::steady_clock::now() - t2 < std::chrono::seconds(5));
  // A new client is served once that one goes.
  d.close();
  pump(s);
  Client e(s.port());
  open(s, e);
}

TEST_CASE("ws server: a connection that never finishes its handshake makes way") {
  WsServer s;
  REQUIRE(s.listen(0));
  s.set_handshake_timeout(std::chrono::milliseconds(100));
  Client idle(s.port());
  idle.write("GET / HTTP/1.1\r\n");  // and nothing more
  Client real(s.port());
  real.write(request(s, good_path(s)));
  bool connected = false;
  const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(3);
  while (!connected && std::chrono::steady_clock::now() < until) {
    for (const auto& e : s.poll(20)) connected = connected || e.kind == WsServer::Event::kConnected;
  }
  CHECK(connected);
  // Connected at once, without waiting for the idle one to time out; that one is closed after.
  const auto later = std::chrono::steady_clock::now() + std::chrono::milliseconds(300);
  while (std::chrono::steady_clock::now() < later) s.poll(20);
  bool closed = false;
  idle.read(&closed);
  CHECK(closed);
}

TEST_CASE("ws server: many idle connections do not keep a real client out") {
  WsServer s;
  REQUIRE(s.listen(0));
  std::vector<std::unique_ptr<Client>> idle;
  for (int i = 0; i < 40; ++i) {
    idle.push_back(std::make_unique<Client>(s.port()));
    idle.back()->write("GET / HTTP/1.1\r\n");
    s.poll(0);
  }
  Client real(s.port());
  real.write(request(s, good_path(s)));
  const auto start = std::chrono::steady_clock::now();
  bool connected = false;
  while (!connected && std::chrono::steady_clock::now() - start < std::chrono::seconds(2)) {
    for (const auto& e : s.poll(10)) connected = connected || e.kind == WsServer::Event::kConnected;
  }
  CHECK(connected);
  CHECK(std::chrono::steady_clock::now() - start < std::chrono::milliseconds(500));
}

TEST_CASE("ws server: a second page while one is connected is told the bridge is busy") {
  WsServer s;
  REQUIRE(s.listen(0));
  Client first(s.port());
  open(s, first);
  Client second(s.port());
  second.write(request(s, good_path(s)));
  const auto ev = pump(s);
  CHECK_FALSE(has(ev, WsServer::Event::kConnected));
  bool closed = false;
  CHECK(text_of(second.read(&closed)).rfind("HTTP/1.1 503", 0) == 0);
  CHECK(closed);
  CHECK(s.has_client());
}

TEST_CASE("ws server: a client that stops answering pings is dropped") {
  WsServer s;
  REQUIRE(s.listen(0));
  Client c(s.port());
  open(s, c);
  // Set after the handshake: open() polls for about 100 ms and reads what arrives, so a ping sent
  // during it would be read there and go unanswered.
  s.set_keepalive(std::chrono::milliseconds(200));
  // Answers the first ping: still connected.
  bool pinged = false;
  const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(2);
  while (!pinged && std::chrono::steady_clock::now() < until) {
    s.poll(10);
    const Bytes got = c.read();
    if (!got.empty() && got[0] == 0x89) {
      pinged = true;
      c.write(frame(0x8A, {}));
    }
  }
  REQUIRE(pinged);
  auto ev = pump(s, 5);
  CHECK_FALSE(has(ev, WsServer::Event::kClosed));
  CHECK(s.has_client());
  // Then goes quiet: dropped after the next ping goes unanswered.
  bool closed_event = false;
  const auto later = std::chrono::steady_clock::now() + std::chrono::seconds(2);
  while (!closed_event && std::chrono::steady_clock::now() < later) {
    for (const auto& e : s.poll(10)) closed_event = closed_event || e.kind == WsServer::Event::kClosed;
  }
  CHECK(closed_event);
  CHECK_FALSE(s.has_client());
}

TEST_CASE("ws server: a close with a code a peer may not send is a protocol error") {
  for (const Bytes& code : {Bytes{0, 0}, Bytes{0x03, 0xED}, Bytes{0x03, 0xEE}, Bytes{0x13, 0x88}}) {
    WsServer s;
    REQUIRE(s.listen(0));
    Client c(s.port());
    open(s, c);
    c.write(frame(0x88, code));
    pump(s);
    CHECK(c.read() == Bytes{0x88, 2, 0x03, 0xEA});  // 1002
  }
}

TEST_CASE("ws server: ping gets pong, close gets close") {
  WsServer s;
  REQUIRE(s.listen(0));
  Client c(s.port());
  open(s, c);
  c.write(frame(0x89, {'h', 'i'}));
  pump(s);
  CHECK(c.read() == Bytes{0x8A, 2, 'h', 'i'});
  c.write(frame(0x88, {0x03, 0xE8}));
  const auto ev = pump(s);
  CHECK(has(ev, WsServer::Event::kClosed));
  bool closed = false;
  CHECK(c.read(&closed) == Bytes{0x88, 2, 0x03, 0xE8});
  CHECK(closed);
}
