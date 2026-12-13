#include <doctest/doctest.h>

#include <cJSON.h>

#include <string>

#include "core/transfer/crc32.hpp"
#include "core/transfer/ride_index.hpp"
#include "core/transfer/sync_server.hpp"
#include "tests/alloc_counter.hpp"
#include "tests/ride_fixtures.hpp"

using namespace hog;
using hog::test::recorded_ride;

namespace {

using Bytes = std::vector<std::uint8_t>;
constexpr std::uint16_t kMtu = 185;

std::uint32_t u32(const Bytes& b, std::size_t at) {
  return static_cast<std::uint32_t>(b[at]) | static_cast<std::uint32_t>(b[at + 1]) << 8 |
         static_cast<std::uint32_t>(b[at + 2]) << 16 | static_cast<std::uint32_t>(b[at + 3]) << 24;
}

Bytes named(std::uint8_t op, const std::string& name) {
  Bytes b{op, static_cast<std::uint8_t>(name.size())};
  b.insert(b.end(), name.begin(), name.end());
  return b;
}

Bytes ack_in(std::uint32_t n) {
  Bytes b{0x07};
  for (int i = 0; i < 4; ++i) b.push_back(static_cast<std::uint8_t>(n >> (8 * i)));
  return b;
}

// Plays the phone: acknowledges every 4096 bytes and reassembles Out until OUT_END.
struct Phone {
  explicit Phone(SyncServer& s) : srv(s) {}
  SyncServer& srv;
  Bytes got;
  std::uint32_t size = 0, crc = 0;
  std::uint8_t kind = 0xFF;
  bool ended = false;
  std::uint16_t next_seq = 0;
  bool seq_ok = true;
  std::vector<Bytes> errors;
  std::uint32_t acked = 0;

  void take(const Outgoing& o) {
    for (const auto& c : o.control) {
      if (c[0] == 0x14) {
        size = u32(c, 1);
        crc = u32(c, 5);
        kind = c[9];
      } else if (c[0] == 0x15) {
        ended = true;
      } else if (c[0] == 0x13) {
        errors.push_back(c);
      }
    }
    for (const auto& f : o.out) {
      const std::uint16_t seq = static_cast<std::uint16_t>(f[0] | f[1] << 8);
      seq_ok = seq_ok && seq == next_seq;
      ++next_seq;
      got.insert(got.end(), f.begin() + 2, f.end());
    }
  }
  void run(const Bytes& request) {
    take(srv.on_control(request, kMtu));
    for (int guard = 0; !ended && errors.empty() && guard < 100000; ++guard) {
      if (got.size() - acked >= 4096 || got.size() == size) {
        acked = static_cast<std::uint32_t>(got.size());
        take(srv.on_control(ack_in(acked), kMtu));
      } else {
        take(srv.pump());
      }
    }
  }
};

struct Fixture {
  MemStorage st;
  RideIndex idx{st};
  SyncServer srv{st, idx};
  Fixture() {
    st.write_atomic("rides/2024-01-01-000000.fit", recorded_ride());
    st.write_atomic("rides/2024-01-02-000000.fit", recorded_ride());
  }
};

}  // namespace

TEST_CASE("sync: list streams the index json") {
  Fixture f;
  Phone p{f.srv};
  p.run({0x04});
  REQUIRE(p.errors.empty());
  CHECK(p.ended);
  CHECK(p.kind == 0);
  CHECK(p.seq_ok);
  REQUIRE(p.got.size() == p.size);
  CHECK(crc32(p.got) == p.crc);
  const std::string json(p.got.begin(), p.got.end());
  cJSON* root = cJSON_Parse(json.c_str());
  REQUIRE(root != nullptr);
  CHECK(cJSON_GetArraySize(cJSON_GetObjectItem(root, "rides")) == 2);
  cJSON_Delete(root);
  CHECK_FALSE(f.srv.busy());
}

TEST_CASE("sync: get streams a ride byte for byte") {
  Fixture f;
  Phone p{f.srv};
  p.run(named(0x05, "2024-01-01-000000.fit"));
  REQUIRE(p.errors.empty());
  CHECK(p.kind == 1);
  CHECK(p.seq_ok);
  CHECK(p.got == recorded_ride());
  CHECK(p.crc == crc32(recorded_ride()));
  CHECK_FALSE(f.srv.busy());
}

TEST_CASE("sync: window stops at 4096 unacknowledged bytes and ack in resumes") {
  Fixture f;
  Phone p{f.srv};
  p.take(f.srv.on_control(named(0x05, "2024-01-01-000000.fit"), kMtu));
  for (int i = 0; i < 50; ++i) p.take(f.srv.pump());
  CHECK(p.got.size() == 4096);
  CHECK(f.srv.busy());
  p.take(f.srv.on_control(ack_in(4096), kMtu));
  for (int i = 0; i < 50; ++i) p.take(f.srv.pump());
  CHECK(p.got.size() == 8192);
  // Every frame fits the MTU.
  CHECK(p.seq_ok);
}

TEST_CASE("sync: out frames fit the mtu") {
  Fixture f;
  const Outgoing o = f.srv.on_control(named(0x05, "2024-01-01-000000.fit"), 23);
  REQUIRE_FALSE(o.out.empty());
  for (const auto& fr : o.out) CHECK(fr.size() <= 23 - 3);
}

TEST_CASE("sync: get of a missing ride or a path is error 10") {
  Fixture f;
  for (const char* n : {"2030-01-01-000000.fit", "../settings.json", "rides/2024-01-01-000000.fit",
                        "current.fit", "index.json", ""}) {
    Phone p{f.srv};
    p.run(named(0x05, n));
    REQUIRE(p.errors.size() == 1);
    CHECK(p.errors[0][1] == 10);
    CHECK_FALSE(f.srv.busy());
  }
}

TEST_CASE("sync: a second request while one runs is busy") {
  Fixture f;
  f.srv.on_control(named(0x05, "2024-01-01-000000.fit"), kMtu);
  const Outgoing o = f.srv.on_control(Bytes{0x04}, kMtu);
  REQUIRE(o.control.size() == 1);
  CHECK(o.control[0][0] == 0x13);
  CHECK(o.control[0][1] == 7);
}

TEST_CASE("sync: mark synced answers done and updates the index") {
  Fixture f;
  const Outgoing o = f.srv.on_control(named(0x06, "2024-01-01-000000.fit"), kMtu);
  REQUIRE(o.control.size() == 1);
  CHECK(o.control[0][0] == 0x12);
  CHECK(std::string(o.control[0].begin() + 2, o.control[0].end()) == "2024-01-01-000000.fit");
  f.idx.refresh();
  CHECK(f.idx.unsynced() == 1);
  CHECK(f.srv.take_marked() == std::vector<std::string>{"2024-01-01-000000.fit"});
  CHECK(f.srv.take_marked().empty());
  const Outgoing bad = f.srv.on_control(named(0x06, "nope.fit"), kMtu);
  REQUIRE(bad.control.size() == 1);
  CHECK(bad.control[0][1] == 10);
}

TEST_CASE("sync: disconnect mid get resets") {
  Fixture f;
  Phone first{f.srv};
  first.take(f.srv.on_control(named(0x05, "2024-01-01-000000.fit"), kMtu));
  CHECK(f.srv.busy());
  f.srv.on_disconnect();
  CHECK_FALSE(f.srv.busy());
  Phone again{f.srv};
  again.run(named(0x05, "2024-01-01-000000.fit"));
  CHECK(again.got == recorded_ride());
}

TEST_CASE("sync: abort stops the transfer") {
  Fixture f;
  f.srv.on_control(named(0x05, "2024-01-01-000000.fit"), kMtu);
  f.srv.on_control(Bytes{0x03}, kMtu);
  CHECK_FALSE(f.srv.busy());
  CHECK(f.srv.pump().out.empty());
}

TEST_CASE("sync: get of a 3 MB ride holds one chunk, at any MTU") {
  MemStorage st;
  Bytes big(3 * 1024 * 1024 + 123);
  for (std::size_t i = 0; i < big.size(); ++i) big[i] = static_cast<std::uint8_t>(i * 7);
  st.write_atomic("rides/2024-01-01-000000.fit", big);
  RideIndex idx(st);
  idx.refresh();
  for (const std::uint16_t mtu : {std::uint16_t{247}, std::uint16_t{23}}) {
    CAPTURE(mtu);
    SyncServer srv(st, idx);
    std::uint32_t crc = kCrc32Init, got = 0, acked = 0;
    bool ended = false;
    std::size_t most_frames = 0;
    alloc::reset_peak();
    const std::size_t before = alloc::live();
    auto take = [&](const Outgoing& o) {
      most_frames = std::max(most_frames, o.out.size());
      for (const auto& c : o.control) ended = ended || c[0] == 0x15;
      for (const auto& fr : o.out) {
        crc = crc32_update(crc, std::span(fr).subspan(2));
        got += static_cast<std::uint32_t>(fr.size() - 2);
      }
    };
    take(srv.on_control(named(0x05, "2024-01-01-000000.fit"), mtu));
    while (!ended) {
      if (got - acked >= 4096 || got == big.size()) {
        acked = got;
        take(srv.on_control(ack_in(acked), mtu));
      } else {
        take(srv.pump());
      }
    }
    const std::size_t peak = alloc::peak() - before;
    CHECK(peak < 8192);
    MESSAGE("MTU " << mtu << ": peak " << peak << " bytes");
    CHECK(most_frames <= SyncServer::kFramesPerCall);
    CHECK(got == big.size());
    CHECK(crc32_final(crc) == crc32(big));
  }
}

TEST_CASE("sync: a ride deleted during GET is error 10, not storage full") {
  Fixture f;
  Phone p(f.srv);
  p.take(f.srv.on_control(Bytes{0x04}, kMtu));  // index the rides
  for (int i = 0; i < 100 && f.srv.busy(); ++i) p.take(f.srv.pump());
  p.acked = 0;
  Phone get(f.srv);
  get.take(f.srv.on_control(named(0x05, "2024-01-01-000000.fit"), kMtu));
  f.st.remove("rides/2024-01-01-000000.fit");
  get.take(f.srv.pump());
  for (int i = 0; i < 100 && get.errors.empty(); ++i) get.take(f.srv.on_control(ack_in(static_cast<std::uint32_t>(get.got.size())), kMtu));
  REQUIRE(get.errors.size() == 1);
  CHECK(get.errors[0][1] == 10);
  CHECK_FALSE(f.srv.busy());
}

TEST_CASE("sync: read settings streams settings.json as kind 2") {
  Fixture f;
  const std::string text = R"({ "version": 1, "units": "imperial", "ftp_w": 300 })";
  f.st.write_atomic("settings.json", Bytes(text.begin(), text.end()));
  Phone p{f.srv};
  p.run({0x08});
  REQUIRE(p.errors.empty());
  CHECK(p.ended);
  CHECK(p.kind == 2);
  CHECK(std::string(p.got.begin(), p.got.end()) == text);
  CHECK(p.crc == crc32(p.got));
}

TEST_CASE("sync: read settings with no settings file sends an empty object") {
  Fixture f;
  Phone p{f.srv};
  p.run({0x08});
  REQUIRE(p.errors.empty());
  CHECK(p.kind == 2);
  CHECK(std::string(p.got.begin(), p.got.end()) == "{}");
}

TEST_CASE("sync: GET and MARK_SYNCED read only the ride they name") {
  hog::test::CountingStorage st;
  RideIndex idx(st);
  SyncServer srv(st, idx);
  for (int i = 0; i < 6; ++i) {
    st.write_atomic("rides/2024-01-0" + std::to_string(i + 1) + "-000000.fit", recorded_ride());
  }
  // A ride the index knows, then a backlog of rides it has not read.
  idx.add(describe_ride_bytes("rides/2024-01-01-000000.fit", recorded_ride()));
  st.fit_read_ats = 0;
  REQUIRE(srv.on_control(named(0x06, "2024-01-01-000000.fit"), kMtu).control[0][0] == 0x12);
  CHECK(st.fit_read_ats == 0);
  const Outgoing get = srv.on_control(named(0x05, "2024-01-01-000000.fit"), kMtu);
  REQUIRE(get.control[0][0] == 0x14);
  // Only the frames being sent were read.
  CHECK(st.fit_read_ats == static_cast<int>(get.out.size()));
  srv.on_disconnect();
  // A ride not read yet is read on its own: one ride's worth, not the backlog.
  st.fit_read_ats = 0;
  REQUIRE(srv.on_control(named(0x06, "2024-01-06-000000.fit"), kMtu).control[0][0] == 0x12);
  const int one_ride = st.fit_read_ats;
  CHECK(one_ride > 0);
  CHECK(one_ride < 2 * static_cast<int>(recorded_ride().size() / 4096 + 2));
}
