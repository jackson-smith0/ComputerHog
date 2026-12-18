#include <doctest/doctest.h>

#include <string>

#include "core/nav/route_library.hpp"
#include "core/transfer/phone_link.hpp"
#include "core/transfer/phone_pairing.hpp"
#include "core/transfer/transfer_service.hpp"
#include "hal/mem_storage.hpp"

using namespace hog;

namespace {

constexpr std::uint16_t kMtu = 185;

Bytes key_of(std::uint8_t fill) { return Bytes(16, fill); }

Bytes hello(const Bytes& key) {
  Bytes b{0x09, static_cast<std::uint8_t>(key.size())};
  b.insert(b.end(), key.begin(), key.end());
  return b;
}

Bytes pair(std::uint32_t code, const Bytes& key, const std::string& name) {
  Bytes b{0x0A};
  for (int i = 0; i < 4; ++i) b.push_back(static_cast<std::uint8_t>(code >> (8 * i)));
  b.insert(b.end(), key.begin(), key.end());
  b.push_back(static_cast<std::uint8_t>(name.size()));
  b.insert(b.end(), name.begin(), name.end());
  return b;
}

std::string message(const Bytes& note) { return std::string(note.begin() + 3, note.end()); }

bool ok(std::string_view, std::string&) { return true; }

struct Fixture {
  MemStorage st;
  RouteLibrary lib{st};
  RideIndex idx{st};
  std::uint32_t next = 123456;
  PhonePairing pairing{&st, [this] { return next; }};
  TransferService svc{st, lib, idx, ConfigChecks{ok, ok, ok}};
  Fixture() { svc.set_pairing(&pairing); }
  Bytes control(const Bytes& f) {
    const Outgoing o = svc.on_control(f, kMtu);
    REQUIRE(o.control.size() == 1);
    return o.control[0];
  }
};

}  // namespace

TEST_CASE("an unpaired connection may only say hello or pair") {
  Fixture f;
  const Bytes n = f.control({0x04});  // LIST
  CHECK(n[0] == 0x13);
  CHECK(n[1] == 11);
  CHECK(message(n) == "not paired");
  CHECK(f.control(hello(key_of(7)))[1] == 11);
  CHECK(f.control(pair(123456, key_of(7), "iPhone"))[1] == 11);  // pairing not open
  CHECK(message(f.control(pair(123456, key_of(7), "iPhone"))) == "pairing is not open on the unit");
}

TEST_CASE("the right code pairs, saves the phone and lets it in") {
  Fixture f;
  f.pairing.open(1000);
  CHECK(f.pairing.code() == 123456);
  const Bytes w = f.control(pair(123456, key_of(7), "iPhone"));
  CHECK(w[0] == 0x16);
  CHECK(std::string(w.begin() + 2, w.end()) == "iPhone");
  CHECK_FALSE(f.pairing.is_open());
  CHECK(f.svc.take_paired() == std::optional<std::string>("iPhone"));
  CHECK(f.svc.phone() == std::optional<std::string>("iPhone"));
  // LIST now works: OUT_START comes back.
  CHECK(f.svc.on_control(Bytes{0x04}, kMtu).control.at(0)[0] == 0x14);

  // A new connection says hello with the same key.
  f.svc.on_disconnect();
  CHECK_FALSE(f.svc.phone());
  CHECK(f.control(hello(key_of(7)))[0] == 0x16);
  CHECK(f.svc.phone() == std::optional<std::string>("iPhone"));

  // Kept across restarts in phones.json.
  PhonePairing again(&f.st, [] { return 0u; });
  CHECK(again.load().empty());
  REQUIRE(again.phones().size() == 1);
  CHECK(again.phones()[0].name == "iPhone");
  CHECK(again.find(key_of(7)));
  CHECK_FALSE(again.find(key_of(8)));
}

TEST_CASE("three wrong codes make a new one") {
  Fixture f;
  f.pairing.open(0);
  Bytes n = f.control(pair(1, key_of(7), "Mac"));
  CHECK(n[1] == 12);
  CHECK(message(n) == "wrong code, 2 tries left");
  CHECK(message(f.control(pair(2, key_of(7), "Mac"))) == "wrong code, 1 try left");
  f.next = 654321;
  CHECK(message(f.control(pair(3, key_of(7), "Mac"))) == "wrong code, the unit shows a new one");
  CHECK(f.pairing.code() == 654321);
  CHECK(f.pairing.is_open());
  CHECK(f.control(pair(123456, key_of(7), "Mac"))[1] == 12);  // the old code no longer works
  CHECK(f.control(pair(654321, key_of(7), "Mac"))[0] == 0x16);
}

TEST_CASE("new codes keep the first deadline, and pairing closes after three codes") {
  Fixture f;
  f.pairing.open(1000);
  const Millis until = f.pairing.open_until();
  for (int code = 1; code <= 2; ++code) {
    for (int i = 0; i < 3; ++i) f.control(pair(1, key_of(7), "Mac"));
    CHECK(f.pairing.is_open());
    CHECK(f.pairing.open_until() == until);
  }
  f.control(pair(1, key_of(7), "Mac"));
  f.control(pair(1, key_of(7), "Mac"));
  const Bytes n = f.control(pair(1, key_of(7), "Mac"));  // the ninth wrong try
  CHECK(n[1] == 12);
  CHECK(message(n) == "too many wrong codes, pairing closed");
  CHECK_FALSE(f.pairing.is_open());
  CHECK(f.control(pair(f.pairing.code(), key_of(7), "Mac"))[1] == 11);
}

TEST_CASE("WELCOME fits the MTU the phone has so far") {
  Fixture f;
  f.pairing.open(0);
  const Outgoing o = f.svc.on_control(pair(123456, key_of(1), "A very long phone name!!"), 23);
  REQUIRE(o.control.size() == 1);
  CHECK(o.control[0][0] == 0x16);
  CHECK(o.control[0].size() <= 20);
}

TEST_CASE("pairing closes after two minutes") {
  Fixture f;
  f.pairing.open(5000);
  CHECK_FALSE(f.pairing.tick(5000 + PhonePairing::kCodeMs - 1));
  CHECK(f.pairing.tick(5000 + PhonePairing::kCodeMs));
  CHECK(f.control(pair(123456, key_of(7), "Mac"))[1] == 11);
}

TEST_CASE("a forgotten phone is refused, even on its open connection") {
  Fixture f;
  f.pairing.open(0);
  f.control(pair(123456, key_of(7), "iPhone"));
  f.pairing.forget(0);
  CHECK(f.control({0x04})[1] == 11);
  CHECK_FALSE(f.svc.phone());
  CHECK(f.control(hello(key_of(7)))[1] == 11);
}

TEST_CASE("pairing again with the same key replaces the phone; the fifth replaces the oldest") {
  Fixture f;
  for (std::uint8_t i = 1; i <= 4; ++i) {
    f.pairing.open(0);
    f.control(pair(123456, key_of(i), "Phone " + std::to_string(i)));
  }
  f.pairing.open(0);
  f.control(pair(123456, key_of(2), "Renamed"));
  REQUIRE(f.pairing.phones().size() == 4);
  CHECK(f.pairing.phones()[3].name == "Renamed");
  f.pairing.open(0);
  f.control(pair(123456, key_of(5), "Fifth"));
  REQUIRE(f.pairing.phones().size() == 4);
  CHECK_FALSE(f.pairing.find(key_of(1)));
  CHECK(f.pairing.phones()[3].name == "Fifth");
}

TEST_CASE("phone names are cleaned and phones.json problems reported") {
  Fixture f;
  f.pairing.open(0);
  f.control(pair(123456, key_of(1), std::string("  \x01Jackson's very long phone name here  ")));
  CHECK(f.pairing.phones()[0].name == "Jackson's very long phon");
  const PhonesLoad l = parse_phones_json(
      R"({"version":1,"phones":[{"name":"A","key":"zz"},{"name":"B","key":"000102030405060708090a0b0c0d0e0f"}]})");
  CHECK(l.errors.size() == 1);
  REQUIRE(l.phones.size() == 1);
  CHECK(l.phones[0].key[15] == 15);
  CHECK(parse_phones_json("").errors.empty());
  CHECK(parse_phones_json("nope").errors.size() == 1);
}

namespace {

struct FakeRadio : PhoneRadio {
  std::vector<PhoneRadioEvent> in;
  std::vector<std::pair<bool, Bytes>> sent;
  std::vector<Advertise> modes;
  std::size_t held = 0;  // pretends this many are still waiting
  void set_advertising(Advertise m) override { modes.push_back(m); }
  void poll(std::vector<PhoneRadioEvent>& out) override {
    for (auto& e : in) out.push_back(std::move(e));
    in.clear();
  }
  void notify(bool out, std::span<const std::uint8_t> b) override {
    sent.emplace_back(out, Bytes(b.begin(), b.end()));
  }
  std::size_t queued() const override { return held; }
  void write(bool data, const Bytes& b) {
    PhoneRadioEvent e;
    e.kind = data ? PhoneRadioEvent::Kind::kData : PhoneRadioEvent::Kind::kControl;
    e.data = b;
    in.push_back(e);
  }
};

}  // namespace

TEST_CASE("phone link: advertises only while a phone is paired or pairing is open") {
  MemStorage st;
  RouteLibrary lib{st};
  RideIndex idx{st};
  PhonePairing pairing{&st, [] { return 42u; }};
  FakeRadio radio;
  PhoneLink link{radio, st, lib, idx, ConfigChecks{ok, ok, ok}, &pairing};
  using A = PhoneRadio::Advertise;
  link.poll(0);
  CHECK(radio.modes == std::vector<A>{A::kOff});
  pairing.open(0);
  link.poll(10);
  CHECK(radio.modes.back() == A::kFast);

  PhoneRadioEvent c;
  c.kind = PhoneRadioEvent::Kind::kConnected;
  c.mtu = 247;
  radio.in.push_back(c);
  radio.write(false, pair(42, key_of(3), "Mac"));
  const PhoneLink::Result r = link.poll(20);
  CHECK(r.paired == std::optional<std::string>("Mac"));
  CHECK(link.phone() == std::optional<std::string>("Mac"));
  REQUIRE_FALSE(radio.sent.empty());
  CHECK(radio.sent.back().second[0] == 0x16);
  link.poll(30);
  CHECK(radio.modes.back() == A::kSlow);

  // Pairing times out with nobody paired: advertising stops.
  pairing.forget(0);
  link.poll(40);
  CHECK(radio.modes.back() == A::kOff);
}

TEST_CASE("phone link: a ride list goes out as OUT_START, Out frames, OUT_END, as the radio takes them") {
  MemStorage st;
  RouteLibrary lib{st};
  RideIndex idx{st};
  FakeRadio radio;
  PhoneLink link{radio, st, lib, idx, ConfigChecks{ok, ok, ok}, nullptr};
  PhoneRadioEvent c;
  c.kind = PhoneRadioEvent::Kind::kConnected;
  c.mtu = 23;
  radio.in.push_back(c);
  radio.write(false, hello(key_of(1)));
  radio.write(false, {0x04});
  radio.held = PhoneLink::kMaxQueued;  // the radio is full: nothing more is asked for
  link.poll(0);
  const std::size_t first = radio.sent.size();
  radio.held = 0;
  link.poll(10);
  CHECK(radio.sent.size() >= first);
  REQUIRE(radio.sent.size() >= 3);
  CHECK(radio.sent[0].second[0] == 0x16);  // WELCOME, no pairing needed
  CHECK_FALSE(radio.sent[1].first);
  CHECK(radio.sent[1].second[0] == 0x14);  // OUT_START
  CHECK(radio.sent.back().second[0] == 0x15);  // OUT_END last
  CHECK_FALSE(radio.sent.back().first);
  for (std::size_t i = 2; i + 1 < radio.sent.size(); ++i) CHECK(radio.sent[i].first);
}
