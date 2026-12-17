// SPDX-License-Identifier: GPL-3.0-or-later
// The phone link's GATT service on the ESP32-S3's Bluetooth LE radio (NimBLE peripheral), next
// to the sensor central in ble_nimble.cpp.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "hal/phone_radio.hpp"

namespace hog::cc700 {

// Registers the GATT service. NimbleCentral calls it after nimble_port_init() and before the
// host task starts.
void phone_gatt_register();
// The host synced (it may also have reset before): names the unit and advertises as asked.
// Runs on the host task.
void phone_on_sync(std::uint8_t own_addr_type);
void phone_on_reset();

// What the phone link needs from the radio. Only one instance; the NimbleCentral must exist
// (it starts the host).
class NimblePhoneRadio : public PhoneRadio {
 public:
  NimblePhoneRadio();
  void set_advertising(Advertise mode) override;
  void poll(std::vector<PhoneRadioEvent>& out) override;
  void notify(bool out, std::span<const std::uint8_t> bytes) override;
  std::size_t queued() const override;
  // "ComputerHog 4F2A" once the radio is ready, empty before.
  std::string name() const;
};

}  // namespace hog::cc700
