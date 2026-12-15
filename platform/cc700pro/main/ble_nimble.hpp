// SPDX-License-Identifier: GPL-3.0-or-later
// The ESP32-S3's own Bluetooth LE radio as a central for bike sensors, on ESP-IDF's NimBLE host.
#pragma once

#include <vector>

#include "hal/ble_central.hpp"

namespace hog::cc700 {

// Starts the controller and the NimBLE host task on construction. Commands are handed to the
// host task (NimBLE is not called from the main task), and its events come back through a
// queue that poll() empties. Only one instance may exist.
class NimbleCentral : public BleCentral {
 public:
  NimbleCentral();
  ~NimbleCentral() override;
  NimbleCentral(const NimbleCentral&) = delete;
  NimbleCentral& operator=(const NimbleCentral&) = delete;

  // False if the radio could not be started (logged); the central then stays not ready().
  bool started() const { return started_; }

  bool ready() const override;
  void start_scan(bool active) override;
  void stop_scan() override;
  bool scanning() const override;
  void connect(const BleAddress& a) override;
  void disconnect(int conn) override;
  void poll(std::vector<BleEvent>& out) override;

 private:
  bool started_ = false;
};

}  // namespace hog::cc700
