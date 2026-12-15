#pragma once

#include <string>
#include <vector>

#include "core/util/time.hpp"
#include "hal/ble_central.hpp"

namespace hog {

// A Bluetooth radio with made-up sensors around it, for the simulator, screenshots and tests.
// Sensors in range advertise on every poll() while a scan runs; a connection succeeds at once
// for a sensor in range and fails otherwise.
class FakeBleCentral : public BleCentral {
 public:
  struct Device {
    BleAddress address;
    std::string name;
    std::vector<std::uint16_t> services;  // advertised and offered
    int rssi = -60;
    int battery_pct = 80;
    bool in_range = true;
    int conn = -1;  // while connected
  };

  // Three sensors: a heart rate strap, a power meter and a speed/cadence sensor.
  static std::vector<Device> sample_devices();

  explicit FakeBleCentral(std::vector<Device> devices = sample_devices());

  bool ready() const override { return true; }
  void start_scan(bool active) override;
  void stop_scan() override { scanning_ = false; }
  bool scanning() const override { return scanning_; }
  void connect(const BleAddress& a) override;
  void disconnect(int conn) override;
  void poll(std::vector<BleEvent>& out) override;

  // Makes a device go out of range (it drops its link) or come back.
  void set_in_range(std::size_t device, bool in_range);
  // Queues one measurement from every connected device, as if a second went by. Values are
  // steady: 142 bpm, 210 W, 60 rpm and 4 wheel turns a second (8.4 m/s on a 2.105 m wheel).
  void send_measurements(Millis now);
  // False makes connection attempts hang with no answer, as a radio can.
  void set_answer_connects(bool answer) { answer_connects_ = answer; }
  // Any event, for tests.
  void push(BleEvent e) { queue_.push_back(std::move(e)); }

  std::vector<Device>& devices() { return devices_; }
  bool last_scan_active() const { return active_; }
  int connects() const { return connects_; }

 private:
  std::vector<Device> devices_;
  std::vector<BleEvent> queue_;
  bool scanning_ = false;
  bool active_ = false;
  bool answer_connects_ = true;
  int next_conn_ = 1;
  int connects_ = 0;
  // Cumulative counters for send_measurements.
  std::uint32_t wheel_revs_ = 0;
  std::uint16_t crank_revs_ = 0;
  std::uint16_t event_1024_ = 0;
};

}  // namespace hog
