#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace hog {

// What the phone link's radio reports: the platform queues these from its own task and the
// phone link takes them on the main loop with poll().
struct PhoneRadioEvent {
  enum class Kind {
    kConnected,     // mtu: a phone connected (the MTU may still grow)
    kMtu,           // mtu: the phone and the unit agreed a new MTU
    kControl,       // data: written to the control characteristic
    kData,          // data: written to the data characteristic
    kDisconnected,
  };
  Kind kind = Kind::kConnected;
  std::uint16_t mtu = 23;
  std::vector<std::uint8_t> data;
};

// The peripheral role of the Bluetooth radio, reduced to the phone link's GATT service
// (docs/phone-transfer-protocol.md). One phone at a time; the unit is only seen by phones
// while it advertises.
class PhoneRadio {
 public:
  enum class Advertise { kOff, kSlow, kFast };
  virtual ~PhoneRadio() = default;
  // kFast while pairing is open, so a phone finds the unit at once; kSlow otherwise. A phone
  // connected stops advertising until it leaves.
  virtual void set_advertising(Advertise mode) = 0;
  virtual void poll(std::vector<PhoneRadioEvent>& out) = 0;
  // Queues a notification on the control (out = false) or Out characteristic. Sent in order.
  virtual void notify(bool out, std::span<const std::uint8_t> bytes) = 0;
  // Notifications queued and not yet sent.
  virtual std::size_t queued() const = 0;
};

}  // namespace hog
