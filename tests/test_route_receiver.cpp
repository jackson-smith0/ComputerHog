#include <doctest/doctest.h>

#include <cstdint>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "core/transfer/crc32.hpp"
#include "core/transfer/route_receiver.hpp"
#include "hal/mem_storage.hpp"
#include "nav_fixtures.hpp"

using namespace hog;

namespace {

using Bytes = std::vector<std::uint8_t>;
using Notes = std::vector<Bytes>;

constexpr std::uint16_t kMtu = 185;  // a typical iPhone MTU: 180-byte payloads

void put_u16(Bytes& b, std::uint16_t v) {
  b.push_back(static_cast<std::uint8_t>(v));
  b.push_back(static_cast<std::uint8_t>(v >> 8));
}

void put_u32(Bytes& b, std::uint32_t v) {
  for (int i = 0; i < 4; ++i) b.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
}

std::uint32_t get_u32(const Bytes& b, std::size_t at) {
  return static_cast<std::uint32_t>(b[at]) | static_cast<std::uint32_t>(b[at + 1]) << 8 |
         static_cast<std::uint32_t>(b[at + 2]) << 16 | static_cast<std::uint32_t>(b[at + 3]) << 24;
}

Bytes start(std::uint32_t size, std::uint32_t crc, std::uint8_t format, const std::string& name) {
  Bytes b{0x01};
  put_u32(b, size);
  put_u32(b, crc);
  b.push_back(format);
  b.push_back(static_cast<std::uint8_t>(name.size()));
  b.insert(b.end(), name.begin(), name.end());
  return b;
}

Bytes data(std::uint16_t seq, const std::uint8_t* p, std::size_t n) {
  Bytes b;
  put_u16(b, seq);
  b.insert(b.end(), p, p + n);
  return b;
}

const Bytes kEnd{0x02};
const Bytes kAbort{0x03};

struct Sent {
  Notes notes;
  void add(const Notes& n) { notes.insert(notes.end(), n.begin(), n.end()); }
  const Bytes& last() const { return notes.back(); }
  int count(std::uint8_t kind) const {
    int c = 0;
    for (const Bytes& n : notes) c += !n.empty() && n[0] == kind;
    return c;
  }
};

// Sends `file` the way the phone does; `seq_skip` drops one data frame to break the sequence.
Sent send(RouteReceiver& rx, const Bytes& file, std::uint8_t format, const std::string& name,
          std::optional<std::uint32_t> crc = std::nullopt, std::optional<std::uint32_t> size = std::nullopt,
          int seq_skip = -1) {
  Sent s;
  s.add(rx.on_control(start(size.value_or(static_cast<std::uint32_t>(file.size())),
                            crc.value_or(crc32(file)), format, name), kMtu));
  REQUIRE(!s.notes.empty());
  if (s.notes[0][0] != 0x10) return s;
  const std::size_t max_payload = static_cast<std::size_t>(s.notes[0][1] | s.notes[0][2] << 8);
  CHECK(max_payload == kMtu - 5);
  std::uint16_t seq = 0;
  for (std::size_t off = 0; off < file.size(); off += max_payload, ++seq) {
    if (seq == seq_skip) continue;
    const std::size_t n = std::min(max_payload, file.size() - off);
    s.add(rx.on_data(data(seq, file.data() + off, n)));
    if (s.notes.back()[0] == 0x13) return s;
  }
  s.add(rx.on_control(kEnd, kMtu));
  return s;
}

std::string done_name(const Bytes& n) {
  REQUIRE(n[0] == 0x12);
  return std::string(n.begin() + 2, n.begin() + 2 + n[1]);
}

int error_code(const Bytes& n) {
  REQUIRE(n[0] == 0x13);
  return n[1];
}

// Frames written by tools/route_sender/make_frames.cjs: [u8 channel, u16 length, bytes] ...
std::optional<std::vector<std::pair<int, Bytes>>> golden(const std::string& file) {
  std::ifstream in(std::string(HOG_BUILD_DIR) + "/route_frames/" + file, std::ios::binary);
  if (!in) return std::nullopt;
  const Bytes all{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
  std::vector<std::pair<int, Bytes>> out;
  for (std::size_t i = 0; i + 3 <= all.size();) {
    const int ch = all[i];
    const std::size_t len = all[i + 1] | all[i + 2] << 8;
    out.emplace_back(ch, Bytes(all.begin() + static_cast<std::ptrdiff_t>(i + 3),
                               all.begin() + static_cast<std::ptrdiff_t>(i + 3 + len)));
    i += 3 + len;
  }
  return out;
}

}  // namespace

TEST_CASE("receiver: golden frames from protocol.js save the route") {
  struct Case { const char* frames; const char* fixture; const char* saved; };
  for (const Case& c : {Case{"gpx.frames", "nav_route.gpx", "routes/Sunday_loop.gpx"},
                        Case{"tcx.frames", "nav_route_cues.tcx", "routes/Col_du_Test.tcx"},
                        Case{"fit.frames", "nav_route.fit", "routes/course.fit"}}) {
    const auto frames = golden(c.frames);
    if (!frames) {
#ifdef HOG_HAVE_NODE
      const std::string why = std::string("golden frames missing (ctest makes them first): ") + c.frames;
      FAIL_CHECK(why);
#else
      const std::string why = std::string("golden frames skipped, node not installed: ") + c.frames;
      MESSAGE(why);
#endif
      continue;
    }
    MemStorage st;
    RouteLibrary lib{st};
    RouteReceiver rx{st, lib};
    Sent s;
    for (const auto& [ch, f] : *frames) s.add(ch == 0 ? rx.on_control(f, kMtu) : rx.on_data(f));
    REQUIRE(!s.notes.empty());
    CHECK(s.notes.front()[0] == 0x10);
    CHECK(done_name(s.last()) == std::string(c.saved).substr(7));
    const auto saved = st.read(c.saved);
    REQUIRE(saved.has_value());
    CHECK(*saved == navfix::read(c.fixture));
    CHECK_FALSE(st.exists(RouteReceiver::kPartPath));
    CHECK(rx.take_received() == std::optional<std::string>(c.saved));
    CHECK_FALSE(rx.take_received().has_value());
  }
}

TEST_CASE("receiver: acks every 4096 bytes") {
  MemStorage st;
  RouteLibrary lib{st};
  RouteReceiver rx{st, lib};
  const Bytes file = navfix::read("nav_route.gpx");
  REQUIRE(file.size() > 3 * 4096);
  const Sent s = send(rx, file, 0, "Loop");
  const int acks = s.count(0x11);
  CHECK(acks == static_cast<int>(file.size() / 4096) + 1);  // plus the one at END
  std::uint32_t prev = 0;
  for (const Bytes& n : s.notes) {
    if (n[0] != 0x11) continue;
    const std::uint32_t got = get_u32(n, 1);
    CHECK(got > prev);
    prev = got;
  }
  CHECK(prev == file.size());
  CHECK(done_name(s.last()) == "Loop.gpx");
}

TEST_CASE("receiver: bad crc, size mismatch and out-of-order seq give the right error and leave no file") {
  const Bytes file = navfix::read("nav_route.gpx");
  {
    MemStorage st;
    RouteLibrary lib{st};
    RouteReceiver rx{st, lib};
    const Sent s = send(rx, file, 0, "Loop", crc32(file) ^ 1);
    CHECK(error_code(s.last()) == 4);
    CHECK(st.list("routes").empty());
  }
  {
    MemStorage st;
    RouteLibrary lib{st};
    RouteReceiver rx{st, lib};
    const Sent s = send(rx, file, 0, "Loop", std::nullopt, static_cast<std::uint32_t>(file.size() + 10));
    CHECK(error_code(s.last()) == 3);
    CHECK(st.list("routes").empty());
  }
  {
    MemStorage st;
    RouteLibrary lib{st};
    RouteReceiver rx{st, lib};
    const Sent s = send(rx, file, 0, "Loop", std::nullopt, std::nullopt, 3);
    CHECK(error_code(s.last()) == 2);
    CHECK(st.list("routes").empty());
    // After an error the receiver is free for a new transfer.
    const Sent again = send(rx, file, 0, "Loop");
    CHECK(done_name(again.last()) == "Loop.gpx");
  }
}

TEST_CASE("receiver: oversize start is refused") {
  MemStorage st;
  RouteLibrary lib{st};
  RouteReceiver rx{st, lib};
  const Notes n = rx.on_control(start(4u * 1024 * 1024 + 1, 0, 0, "Huge"), kMtu);
  REQUIRE(n.size() == 1);
  CHECK(error_code(n[0]) == 1);
  const Notes empty = rx.on_control(start(0, 0, 0, "Empty"), kMtu);
  CHECK(error_code(empty[0]) == 3);
  const Notes bad_format = rx.on_control(start(10, 0, 7, "X"), kMtu);
  CHECK(error_code(bad_format[0]) == 5);
  const Notes cut = rx.on_control(Bytes{0x01, 1, 2}, kMtu);
  CHECK(error_code(cut[0]) == 5);
}

TEST_CASE("receiver: a jpeg sent as gpx is not a route file") {
  MemStorage st;
  RouteLibrary lib{st};
  RouteReceiver rx{st, lib};
  Bytes jpeg{0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x10, 'J', 'F', 'I', 'F'};
  jpeg.resize(5000, 0x42);
  const Sent s = send(rx, jpeg, 0, "photo");
  CHECK(error_code(s.last()) == 5);
  CHECK(st.list("routes").empty());
  CHECK_FALSE(rx.take_received().has_value());
}

TEST_CASE("receiver: disconnect mid-transfer drops the partial file") {
  MemStorage st;
  RouteLibrary lib{st};
  RouteReceiver rx{st, lib};
  const Bytes file = navfix::read("nav_route.gpx");
  const Notes ready = rx.on_control(start(static_cast<std::uint32_t>(file.size()), crc32(file), 0, "Loop"), kMtu);
  REQUIRE(ready[0][0] == 0x10);
  rx.on_data(data(0, file.data(), 100));
  CHECK(st.exists(RouteReceiver::kPartPath));
  rx.on_disconnect();
  CHECK_FALSE(st.exists(RouteReceiver::kPartPath));
  CHECK(st.list("routes").empty());
  // Data arriving after the drop is ignored; a fresh start works.
  CHECK(rx.on_data(data(1, file.data() + 100, 100)).empty());
  const Sent s = send(rx, file, 0, "Loop");
  CHECK(done_name(s.last()) == "Loop.gpx");

  // The phone can also give up.
  rx.on_control(start(static_cast<std::uint32_t>(file.size()), crc32(file), 0, "Loop"), kMtu);
  rx.on_data(data(0, file.data(), 100));
  const Notes aborted = rx.on_control(kAbort, kMtu);
  CHECK(error_code(aborted.back()) == 8);
  CHECK_FALSE(st.exists(RouteReceiver::kPartPath));
}

TEST_CASE("receiver: same name twice keeps both") {
  MemStorage st;
  RouteLibrary lib{st};
  RouteReceiver rx{st, lib};
  const Bytes a = navfix::read("nav_route.gpx");
  const Bytes b = navfix::read("nav_loop.gpx");
  CHECK(done_name(send(rx, a, 0, "Big Loop/../x").last()) == "Big_Loopx.gpx");
  CHECK(done_name(send(rx, b, 0, "Big Loop/../x").last()) == "Big_Loopx-2.gpx");
  CHECK(*st.read("routes/Big_Loopx.gpx") == a);
  CHECK(*st.read("routes/Big_Loopx-2.gpx") == b);
  for (const std::string& f : st.list("routes")) CHECK(f.find('/') == std::string::npos);
}

TEST_CASE("receiver: start while busy answers busy") {
  MemStorage st;
  RouteLibrary lib{st};
  RouteReceiver rx{st, lib};
  const Bytes file = navfix::read("nav_route.gpx");
  rx.on_control(start(static_cast<std::uint32_t>(file.size()), crc32(file), 0, "One"), kMtu);
  rx.on_data(data(0, file.data(), 100));
  const Notes busy = rx.on_control(start(10, 0, 0, "Two"), kMtu);
  CHECK(error_code(busy[0]) == 7);
  // The first transfer carries on.
  std::uint16_t seq = 1;
  for (std::size_t off = 100; off < file.size(); off += 180, ++seq) {
    const Notes n = rx.on_data(data(seq, file.data() + off, std::min<std::size_t>(180, file.size() - off)));
    for (const Bytes& x : n) CHECK(x[0] != 0x13);
  }
  CHECK(done_name(rx.on_control(kEnd, kMtu).back()) == "One.gpx");
}
