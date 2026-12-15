#include <doctest/doctest.h>

#include <string>

#include "core/sensors/sensor_manager.hpp"
#include "hal/fake_ble_central.hpp"
#include "hal/mem_storage.hpp"

using namespace hog;

namespace {

std::string file_text(MemStorage& st, const char* path) {
  const auto b = st.read(path);
  return b ? std::string(b->begin(), b->end()) : std::string();
}

void put_text(MemStorage& st, const char* path, const std::string& text) {
  st.write_atomic(path, std::span(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
}

struct Rig {
  MemStorage storage;
  FakeBleCentral radio;
  RideEngine engine{UserProfile{}};
  SensorManager sensors{radio, &storage, engine};
  Millis now = 0;

  void step(int polls = 1) {
    for (int i = 0; i < polls; ++i) {
      now += 100;
      sensors.poll(now);
    }
  }
  // Searches, then pairs the sample device `i`.
  void pair(std::size_t i) {
    sensors.start_search();
    step(2);
    REQUIRE(sensors.pair(radio.devices()[i].address));
    sensors.stop_search();
  }
};

}  // namespace

TEST_CASE("BLE addresses print and parse") {
  BleAddress a;
  REQUIRE(parse_ble_address("c4:7C:8d:6A:3F:21", 1, a));
  CHECK(to_string(a) == "C4:7C:8D:6A:3F:21");
  CHECK(a.type == 1);
  CHECK_FALSE(parse_ble_address("C4:7C:8D:6A:3F", 0, a));
  CHECK_FALSE(parse_ble_address("C4-7C-8D-6A-3F-21", 0, a));
  CHECK_FALSE(parse_ble_address("C4:7C:8D:6A:3F:2G", 0, a));
}

TEST_CASE("sensor kind comes from the advertised services, power first") {
  using namespace ble_uuid;
  CHECK(sensor_kind_from_services({kHeartRateService}) == SensorKind::kHeartRate);
  CHECK(sensor_kind_from_services({kCyclingSpeedCadenceService, kCyclingPowerService}) ==
        SensorKind::kPower);
  CHECK(sensor_kind_from_services({kCyclingSpeedCadenceService}) == SensorKind::kSpeedCadence);
  CHECK_FALSE(sensor_kind_from_services({kBatteryService}).has_value());
  CHECK_FALSE(sensor_kind_from_services({}).has_value());
}

TEST_CASE("sensors.json round trip and problems") {
  const std::vector<PairedSensor> list{
      {"HRM-Dual:3F21", {{0xC4, 0x7C, 0x8D, 0x6A, 0x3F, 0x21}, 1}, SensorKind::kHeartRate},
      {"Wheel", {{0x01, 0x02, 0x03, 0x04, 0x05, 0x06}, 0}, SensorKind::kSpeedCadence},
  };
  const SensorsLoad back = parse_sensors_json(write_sensors_json(list));
  CHECK(back.errors.empty());
  CHECK(back.sensors == list);

  CHECK(parse_sensors_json("").sensors.empty());
  CHECK(parse_sensors_json("").errors.empty());
  CHECK(parse_sensors_json("{").errors.size() == 1);
  CHECK(parse_sensors_json(R"({"version":2,"sensors":[]})").errors.size() == 1);

  const SensorsLoad bad = parse_sensors_json(R"({"version":1,"sensors":[
    {"name":"ok","address":"01:02:03:04:05:06","kind":"power"},
    {"name":"bad address","address":"01:02","kind":"power"},
    {"name":"bad kind","address":"01:02:03:04:05:07","kind":"radar"},
    {"name":"again","address":"01:02:03:04:05:06","kind":"power"},
    {"address":"01:02:03:04:05:08","kind":"heart_rate"}]})");
  CHECK(bad.errors.size() == 3);
  REQUIRE(bad.sensors.size() == 2);
  CHECK(bad.sensors[0].name == "ok");
  CHECK(bad.sensors[0].address.type == 0);
  CHECK(bad.sensors[1].name == "Sensor 0508");  // no name: made from the address
}

TEST_CASE("searching lists nearby sensors with their names") {
  Rig r;
  r.step();
  CHECK_FALSE(r.radio.scanning());  // nothing paired, not searching: the radio rests
  r.sensors.start_search();
  r.step();
  CHECK(r.radio.scanning());
  CHECK(r.radio.last_scan_active());
  r.step();
  REQUIRE(r.sensors.found().size() == 3);
  CHECK(r.sensors.found()[0].name == "HRM-Dual:3F21");
  CHECK(r.sensors.found()[0].kind == SensorKind::kHeartRate);
  CHECK(r.sensors.found()[1].kind == SensorKind::kPower);
  CHECK(r.sensors.found()[2].kind == SensorKind::kSpeedCadence);
  r.sensors.stop_search();
  r.step();
  CHECK(r.sensors.found().empty());
  CHECK_FALSE(r.radio.scanning());
}

TEST_CASE("a name from the scan response joins the advert that had the services") {
  FakeBleCentral radio{{}};
  RideEngine engine{UserProfile{}};
  SensorManager sensors{radio, nullptr, engine};
  sensors.start_search();
  sensors.poll(0);
  BleEvent adv;
  adv.address = {{1, 2, 3, 4, 5, 6}, 1};
  adv.services = {ble_uuid::kHeartRateService};
  radio.push(adv);
  BleEvent other;  // not a bike sensor: never listed
  other.address = {{9, 9, 9, 9, 9, 9}, 1};
  other.name = "Headphones";
  radio.push(other);
  sensors.poll(100);
  REQUIRE(sensors.found().size() == 1);
  CHECK(sensors.found()[0].name == "Sensor 0506");
  const auto rev = sensors.revision();
  BleEvent rsp;
  rsp.address = adv.address;
  rsp.name = "Polar H10 A1\x01";  // a control character is dropped
  radio.push(rsp);
  sensors.poll(200);
  CHECK(sensors.found()[0].name == "Polar H10 A1");
  CHECK(sensors.revision() != rev);
}

TEST_CASE("pairing saves the sensor, connects it and feeds the ride engine") {
  Rig r;
  r.pair(0);
  CHECK(r.sensors.paired_count() == 1);
  CHECK(file_text(r.storage, SensorManager::kFile).find("C4:7C:8D:6A:3F:21") != std::string::npos);
  r.step(3);
  REQUIRE(r.sensors.status().size() == 1);
  CHECK(r.sensors.status()[0].state == LinkState::kConnected);
  CHECK(r.sensors.status()[0].battery_pct == 90);
  CHECK(r.sensors.connected_count() == 1);
  CHECK_FALSE(r.radio.scanning());  // everything connected: no scan

  r.pair(1);
  r.pair(2);
  r.step(10);
  CHECK(r.sensors.connected_count() == 3);
  for (int s = 0; s < 3; ++s) {
    r.now += 1000;
    r.radio.send_measurements(r.now);
    r.sensors.poll(r.now);
    r.engine.tick(r.now);
  }
  const RideSnapshot& snap = r.engine.snapshot();
  CHECK(snap.heart_rate == 142);
  CHECK(snap.power_instant == 210);
  REQUIRE(snap.cadence_rpm.has_value());
  CHECK(*snap.cadence_rpm == doctest::Approx(60.0));
  CHECK(snap.speed_connected);
  CHECK(snap.hr_connected);
  CHECK(snap.power_connected);
}

TEST_CASE("a strap without skin contact gives no heart rate") {
  Rig r;
  r.pair(0);
  r.step(3);
  BleEvent e;
  e.kind = BleEvent::Kind::kNotify;
  e.conn = r.radio.devices()[0].conn;
  e.uuid = ble_uuid::kHeartRateMeasurement;
  e.data = {0x04, 120};  // contact supported, not detected
  r.radio.push(e);
  r.step();
  r.engine.tick(r.now);
  CHECK_FALSE(r.engine.snapshot().heart_rate.has_value());
}

TEST_CASE("a dropped sensor comes back by itself") {
  Rig r;
  r.pair(0);
  r.step(3);
  REQUIRE(r.sensors.connected_count() == 1);
  r.radio.set_in_range(0, false);
  r.step();
  CHECK(r.sensors.status()[0].state == LinkState::kSearching);
  CHECK(r.radio.scanning());
  CHECK_FALSE(r.radio.last_scan_active());  // passive while only reconnecting
  r.step(50);
  CHECK(r.sensors.status()[0].state == LinkState::kSearching);
  r.radio.set_in_range(0, true);
  r.step(2);
  CHECK(r.sensors.status()[0].state == LinkState::kConnected);
}

TEST_CASE("a failed attempt waits before the same sensor is tried again") {
  Rig r;
  r.pair(0);
  r.step(3);
  r.radio.set_in_range(0, false);
  r.step();
  const int before = r.radio.connects();
  // The sensor is heard but the connection fails (it went away again).
  BleEvent adv;
  adv.address = r.radio.devices()[0].address;
  adv.services = {ble_uuid::kHeartRateService};
  r.now += SensorManager::kRetryDelayMs;
  r.radio.push(adv);
  r.sensors.poll(r.now);
  CHECK(r.radio.connects() == before + 1);
  r.step();
  CHECK(r.sensors.status()[0].state == LinkState::kSearching);
  r.radio.push(adv);
  r.step();
  CHECK(r.radio.connects() == before + 1);  // too soon
  r.now += SensorManager::kRetryDelayMs;
  r.radio.push(adv);
  r.sensors.poll(r.now);
  CHECK(r.radio.connects() == before + 2);
}

TEST_CASE("one connection attempt at a time, and stuck ones time out") {
  FakeBleCentral radio{{}};
  RideEngine engine{UserProfile{}};
  MemStorage storage;
  put_text(storage, SensorManager::kFile, R"({"version":1,"sensors":[
    {"name":"A","address":"01:02:03:04:05:06","kind":"heart_rate"},
    {"name":"B","address":"01:02:03:04:05:07","kind":"power"}]})");
  SensorManager sensors{radio, &storage, engine};
  CHECK(sensors.load().empty());
  REQUIRE(sensors.paired_count() == 2);
  sensors.poll(0);
  CHECK(radio.scanning());
  for (const auto& s : sensors.status()) {
    BleEvent adv;
    adv.address = s.sensor.address;
    radio.push(adv);
  }
  sensors.poll(100);
  CHECK(radio.connects() == 1);  // the fake has no such devices: it fails at once
  sensors.poll(200);
  // A was refused; B is heard again and goes now.
  BleEvent adv;
  adv.address = sensors.status()[1].sensor.address;
  radio.push(adv);
  sensors.poll(300);
  CHECK(radio.connects() == 2);

  // An attempt the radio never answers is given up after the timeout.
  FakeBleCentral silent{{}};
  silent.set_answer_connects(false);
  SensorManager s2{silent, &storage, engine};
  s2.load();
  BleEvent up;
  up.kind = BleEvent::Kind::kConnected;
  up.address = s2.status()[0].sensor.address;
  up.conn = 7;
  BleEvent heard;
  heard.address = up.address;
  silent.push(heard);
  s2.poll(0);
  silent.push(up);  // connected, but discovery never finishes
  s2.poll(100);
  CHECK(s2.status()[0].state == LinkState::kConnecting);
  s2.poll(SensorManager::kConnectTimeoutMs + 1);
  CHECK(s2.status()[0].state == LinkState::kSearching);
}

TEST_CASE("a second heart rate strap replaces the first, forgetting drops the link") {
  std::vector<FakeBleCentral::Device> devs = FakeBleCentral::sample_devices();
  FakeBleCentral::Device second = devs[0];
  second.address.bytes[5] = 0x99;
  second.name = "Strap two";
  devs.push_back(second);
  MemStorage storage;
  FakeBleCentral radio{devs};
  RideEngine engine{UserProfile{}};
  SensorManager sensors{radio, &storage, engine};
  sensors.start_search();
  sensors.poll(0);
  sensors.poll(100);
  REQUIRE(sensors.pair(devs[0].address));
  REQUIRE(sensors.pair(devs[2].address));
  sensors.poll(200);
  sensors.poll(300);
  sensors.poll(400);
  sensors.poll(500);
  CHECK(sensors.connected_count() == 2);
  REQUIRE(sensors.pair(second.address));
  CHECK(sensors.paired_count() == 2);
  CHECK(sensors.status()[0].sensor.name == "SPD-CAD 2E9C");
  CHECK(sensors.status()[1].sensor.name == "Strap two");
  CHECK(radio.devices()[0].conn < 0);  // the old strap was let go

  sensors.forget(0);
  CHECK(radio.devices()[2].conn < 0);
  CHECK(sensors.paired_count() == 1);
  const SensorsLoad saved = parse_sensors_json(file_text(storage, SensorManager::kFile));
  REQUIRE(saved.sensors.size() == 1);
  CHECK(saved.sensors[0].name == "Strap two");
}

TEST_CASE("sensors.json keeps one strap, one power meter and two speed/cadence sensors") {
  const SensorsLoad l = parse_sensors_json(R"({"version":1,"sensors":[
    {"name":"a","address":"01:02:03:04:05:01","kind":"speed_cadence"},
    {"name":"b","address":"01:02:03:04:05:02","kind":"speed_cadence"},
    {"name":"c","address":"01:02:03:04:05:03","kind":"speed_cadence"},
    {"name":"d","address":"01:02:03:04:05:04","kind":"heart_rate"},
    {"name":"e","address":"01:02:03:04:05:05","kind":"heart_rate"}]})");
  CHECK(l.errors.size() == 2);
  CHECK(l.sensors.size() == 3);
  CHECK(SensorManager::kMaxPaired <= 4);  // CONFIG_BT_NIMBLE_MAX_CONNECTIONS
}

TEST_CASE("a third speed/cadence sensor is refused") {
  std::vector<FakeBleCentral::Device> devs;
  for (std::uint8_t i = 1; i <= 3; ++i) {
    FakeBleCentral::Device d;
    d.address = {{0xD0, 0, 0, 0, 0, i}, 1};
    d.name = "Speed " + std::to_string(i);
    d.services = {ble_uuid::kCyclingSpeedCadenceService};
    devs.push_back(d);
  }
  FakeBleCentral radio{devs};
  RideEngine engine{UserProfile{}};
  SensorManager sensors{radio, nullptr, engine};
  sensors.start_search();
  sensors.poll(0);
  sensors.poll(100);
  CHECK(sensors.pair(devs[0].address));
  CHECK(sensors.can_pair(SensorKind::kSpeedCadence));
  CHECK(sensors.pair(devs[1].address));
  CHECK_FALSE(sensors.can_pair(SensorKind::kSpeedCadence));
  CHECK_FALSE(sensors.pair(devs[2].address));
  CHECK(sensors.paired_count() == 2);
  CHECK(sensors.can_pair(SensorKind::kHeartRate));
}

TEST_CASE("wheel data comes from one sensor, so distance is not counted twice") {
  // A trainer reporting power and speed, and a speed sensor on the same wheel.
  Rig r;
  r.pair(1);
  r.pair(2);
  r.step(10);
  REQUIRE(r.sensors.connected_count() == 2);
  r.engine.start(r.now);
  double before = 0;
  for (int s = 0; s < 12; ++s) {
    r.now += 1000;
    // Both send wheel data: the trainer as CSC too.
    BleEvent e;
    e.kind = BleEvent::Kind::kNotify;
    e.conn = r.radio.devices()[1].conn;
    e.uuid = ble_uuid::kCscMeasurement;
    const auto revs = static_cast<std::uint32_t>(s * 4);
    const auto t = static_cast<std::uint16_t>(s * 1024);
    e.data = {0x01, std::uint8_t(revs), std::uint8_t(revs >> 8), 0, 0, std::uint8_t(t), std::uint8_t(t >> 8)};
    r.radio.push(e);
    r.radio.send_measurements(r.now);
    r.sensors.poll(r.now);
    r.engine.tick(r.now);
    if (s == 1) before = r.engine.snapshot().distance_m;
  }
  // 10 s at 4 turns a second on a 2.105 m wheel from one source: about 84 m, not 168.
  CHECK(r.engine.snapshot().distance_m - before == doctest::Approx(84.2).epsilon(0.05));

  // The source drops: the other one takes over.
  r.radio.set_in_range(1, false);
  r.sensors.poll(r.now);
  const double at_drop = r.engine.snapshot().distance_m;
  for (int s = 0; s < 6; ++s) {
    r.now += 1000;
    r.radio.send_measurements(r.now);
    r.sensors.poll(r.now);
    r.engine.tick(r.now);
  }
  CHECK(r.engine.snapshot().distance_m > at_drop + 30);
}

TEST_CASE("repeated failures wait longer before the next attempt") {
  Rig r;
  r.pair(0);
  r.step(3);
  r.radio.set_in_range(0, false);
  r.step();
  r.radio.set_answer_connects(true);
  BleEvent adv;
  adv.address = r.radio.devices()[0].address;
  adv.services = {ble_uuid::kHeartRateService};
  // Each attempt fails (out of range). Find how long until the next one is made.
  std::vector<Millis> gaps;
  Millis last = r.now;
  int connects = r.radio.connects();
  while (gaps.size() < 6) {
    r.now += 500;
    r.radio.push(adv);
    r.sensors.poll(r.now);
    if (r.radio.connects() != connects) {
      connects = r.radio.connects();
      gaps.push_back(r.now - last);
      last = r.now;
    }
  }
  CHECK(gaps[2] > gaps[1]);
  CHECK(gaps[4] > gaps[3]);
  CHECK(gaps[5] <= SensorManager::kMaxRetryDelayMs + 1000);
  // Once it connects, the next dropout is retried soon again.
  r.step();  // the last failure is taken in
  r.radio.set_in_range(0, true);
  r.now += SensorManager::kMaxRetryDelayMs;
  r.step(10);
  CHECK(r.sensors.status()[0].state == LinkState::kConnected);
}
