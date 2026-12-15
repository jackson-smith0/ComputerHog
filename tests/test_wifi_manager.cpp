#include <doctest/doctest.h>

#include <string>

#include "core/net/wifi_manager.hpp"
#include "hal/fake_wireless.hpp"
#include "hal/mem_storage.hpp"

using namespace hog;

namespace {

std::string text(MemStorage& st, const char* path) {
  const auto b = st.read(path);
  return b ? std::string(b->begin(), b->end()) : std::string();
}

void put(MemStorage& st, const std::string& json) {
  st.write_atomic("wifi.json", std::vector<std::uint8_t>(json.begin(), json.end()));
}

}  // namespace

TEST_CASE("wifi: wifi.json round trip, skipping bad entries") {
  const std::vector<SavedNetwork> in{{"Home", "password1"}, {"Cafe", ""}};
  CHECK(parse_wifi_json(write_wifi_json(in)).size() == 2);
  const auto out = parse_wifi_json(R"({"version":1,"networks":[
    {"ssid":"Good","password":"12345678"},
    {"ssid":"","password":"x"},
    {"ssid":"ThisNameIsLongerThanThirtyTwoBytes!","password":"x"},
    {"ssid":"NoPassword"},
    {"ssid":"LongKey","password":"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"},
    {"ssid":7,"password":"x"}]})");
  REQUIRE(out.size() == 1);
  CHECK(out[0].ssid == "Good");
  CHECK(parse_wifi_json("not json").empty());
  CHECK(parse_wifi_json("").empty());
}

TEST_CASE("wifi: the radio is on only while open") {
  FakeWifiRadio radio;
  WifiManager w{radio, nullptr};
  CHECK_FALSE(radio.powered);
  w.open();
  CHECK(radio.powered);
  CHECK(w.scanning());
  CHECK(radio.scans == 1);
  w.close();
  CHECK_FALSE(radio.powered);
  CHECK_FALSE(w.poll());
}

TEST_CASE("wifi: scan results are one per name, joined and saved first, then by signal") {
  FakeWifiRadio radio;
  radio.in_range = {{"Weak", -85, true}, {"Strong", -40, true}, {"Saved", -75, true},
                    {"Strong", -70, true}, {"", -30, false}};
  MemStorage st;
  put(st, write_wifi_json({{"Saved", "password9"}}));
  radio.passwords["Saved"] = "password9";
  WifiManager w{radio, &st};
  w.open();
  radio.step();
  CHECK(w.poll());
  REQUIRE(w.networks().size() == 3);  // the hidden network has no name
  CHECK(w.networks()[0].ssid == "Saved");
  CHECK(w.networks()[1].ssid == "Strong");
  CHECK(w.networks()[1].rssi == -40);
  CHECK(w.networks()[2].ssid == "Weak");
  // The saved network in range is joined by itself.
  CHECK(radio.link().state == WifiLinkState::kConnecting);
  radio.step();
  CHECK(w.poll());
  CHECK(w.link().state == WifiLinkState::kConnected);
  CHECK(w.link().ssid == "Saved");
}

TEST_CASE("wifi: a network is remembered only once joined, most recent first, at most 8") {
  FakeWifiRadio radio;
  MemStorage st;
  WifiManager w{radio, &st};
  w.open();
  radio.step();
  w.poll();
  w.join("Hog Barn", "wrong");
  radio.step();
  w.poll();
  CHECK(w.failed_ssid() == "Hog Barn");
  CHECK(w.failure() == WifiFailure::kWrongPassword);
  CHECK(w.saved().empty());
  CHECK_FALSE(st.exists("wifi.json"));
  w.join("Hog Barn", "oinkoink");
  CHECK(w.failed_ssid().empty());
  radio.step();
  w.poll();
  REQUIRE(w.saved().size() == 1);
  w.join("Cafe Velo", "");
  radio.step();
  w.poll();
  REQUIRE(w.saved().size() == 2);
  CHECK(w.saved()[0].ssid == "Cafe Velo");
  CHECK(parse_wifi_json(text(st, "wifi.json")).size() == 2);
  // A new manager (the next start) reads them back.
  WifiManager again{radio, &st};
  CHECK(again.is_saved("Hog Barn"));

  for (int i = 0; i < 10; ++i) {
    const std::string name = "Net" + std::to_string(i);
    radio.in_range.push_back({name, -60, false});
    w.join(name, "");
    radio.step();
    w.poll();
  }
  CHECK(w.saved().size() == WifiManager::kMaxSaved);
  CHECK(w.saved()[0].ssid == "Net9");
  CHECK_FALSE(w.is_saved("Hog Barn"));
}

TEST_CASE("wifi: a network out of range fails as not found") {
  FakeWifiRadio radio;
  WifiManager w{radio, nullptr};
  w.open();
  w.join("Far away", "12345678");
  radio.step();
  w.poll();
  CHECK(w.failure() == WifiFailure::kNotFound);
}
