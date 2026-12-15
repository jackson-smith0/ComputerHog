#include "hal/fake_ble_central.hpp"

#include <algorithm>

namespace hog {

std::vector<FakeBleCentral::Device> FakeBleCentral::sample_devices() {
  using namespace ble_uuid;
  return {
      Device{{{0xC4, 0x7C, 0x8D, 0x6A, 0x3F, 0x21}, 1}, "HRM-Dual:3F21", {kHeartRateService}, -58, 90},
      Device{{{0xE8, 0x12, 0x40, 0x9B, 0x77, 0x05}, 1}, "4iiii 77050",
             {kCyclingPowerService, kCyclingSpeedCadenceService}, -66, 64},
      Device{{{0xD2, 0x0A, 0x55, 0x10, 0x2E, 0x9C}, 1}, "SPD-CAD 2E9C",
             {kCyclingSpeedCadenceService}, -74, 35},
  };
}

FakeBleCentral::FakeBleCentral(std::vector<Device> devices) : devices_(std::move(devices)) {}

void FakeBleCentral::start_scan(bool active) {
  scanning_ = true;
  active_ = active;
}

void FakeBleCentral::connect(const BleAddress& a) {
  ++connects_;
  scanning_ = false;  // as on the radio: a connection attempt ends the scan
  if (!answer_connects_) return;
  auto it = std::find_if(devices_.begin(), devices_.end(),
                         [&](const Device& d) { return d.address == a; });
  if (it == devices_.end() || !it->in_range || it->conn >= 0) {
    BleEvent e;
    e.kind = BleEvent::Kind::kConnectFailed;
    e.address = a;
    queue_.push_back(e);
    return;
  }
  it->conn = next_conn_++;
  BleEvent up;
  up.kind = BleEvent::Kind::kConnected;
  up.address = a;
  up.conn = it->conn;
  queue_.push_back(up);
  BleEvent battery;
  battery.kind = BleEvent::Kind::kNotify;
  battery.conn = it->conn;
  battery.uuid = ble_uuid::kBatteryLevel;
  battery.data = {static_cast<std::uint8_t>(it->battery_pct)};
  queue_.push_back(battery);
  BleEvent ready;
  ready.kind = BleEvent::Kind::kReady;
  ready.conn = it->conn;
  ready.services = it->services;
  queue_.push_back(ready);
}

void FakeBleCentral::disconnect(int conn) {
  for (Device& d : devices_) {
    if (d.conn == conn && conn >= 0) {
      d.conn = -1;
      BleEvent e;
      e.kind = BleEvent::Kind::kDisconnected;
      e.conn = conn;
      queue_.push_back(e);
    }
  }
}

void FakeBleCentral::poll(std::vector<BleEvent>& out) {
  if (scanning_) {
    for (const Device& d : devices_) {
      if (!d.in_range || d.conn >= 0) continue;
      BleEvent adv;
      adv.kind = BleEvent::Kind::kAdvert;
      adv.address = d.address;
      adv.services = d.services;
      adv.rssi = d.rssi;
      // Names only come back for an active scan (in the scan response).
      if (active_) adv.name = d.name;
      queue_.push_back(adv);
    }
  }
  for (BleEvent& e : queue_) out.push_back(std::move(e));
  queue_.clear();
}

void FakeBleCentral::set_in_range(std::size_t device, bool in_range) {
  if (device >= devices_.size()) return;
  Device& d = devices_[device];
  d.in_range = in_range;
  if (!in_range && d.conn >= 0) disconnect(d.conn);
}

void FakeBleCentral::send_measurements(Millis /*now*/) {
  using namespace ble_uuid;
  // One second of riding: 4 wheel turns and 1 crank turn, each event time one second on.
  event_1024_ = static_cast<std::uint16_t>(event_1024_ + 1024);
  wheel_revs_ += 4;
  crank_revs_ = static_cast<std::uint16_t>(crank_revs_ + 1);
  const std::uint16_t crank_t = event_1024_;
  const std::uint16_t wheel_t = event_1024_;
  for (const Device& d : devices_) {
    if (d.conn < 0) continue;
    auto send = [&](std::uint16_t uuid, std::vector<std::uint8_t> data) {
      BleEvent e;
      e.kind = BleEvent::Kind::kNotify;
      e.conn = d.conn;
      e.uuid = uuid;
      e.data = std::move(data);
      queue_.push_back(std::move(e));
    };
    const auto lo = [](unsigned v) { return static_cast<std::uint8_t>(v & 0xFF); };
    const auto hi = [](unsigned v) { return static_cast<std::uint8_t>((v >> 8) & 0xFF); };
    if (std::find(d.services.begin(), d.services.end(), kCyclingPowerService) != d.services.end()) {
      // Flags 0x0020: crank revolution data present.
      send(kCyclingPowerMeasurement,
           {0x20, 0x00, lo(210), hi(210), lo(crank_revs_), hi(crank_revs_), lo(crank_t), hi(crank_t)});
    } else if (std::find(d.services.begin(), d.services.end(), kCyclingSpeedCadenceService) !=
               d.services.end()) {
      send(kCscMeasurement,
           {0x03, lo(wheel_revs_), hi(wheel_revs_), lo(wheel_revs_ >> 16), hi(wheel_revs_ >> 16),
            lo(wheel_t), hi(wheel_t), lo(crank_revs_), hi(crank_revs_), lo(crank_t), hi(crank_t)});
    } else if (std::find(d.services.begin(), d.services.end(), kHeartRateService) !=
               d.services.end()) {
      send(kHeartRateMeasurement, {0x00, 142});
    }
  }
}

}  // namespace hog
