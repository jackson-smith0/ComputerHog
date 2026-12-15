#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace hog {

// A Bluetooth LE device address with its type (public or random), as the radio reports it.
struct BleAddress {
  std::array<std::uint8_t, 6> bytes{};  // most significant byte first, as printed
  std::uint8_t type = 0;                // 0 public, 1 random

  bool operator==(const BleAddress&) const = default;
};

// "C4:7C:8D:6A:3F:21": the bytes only, as sensor makers print them.
std::string to_string(const BleAddress& a);
// Accepts the form to_string writes; false for anything else.
bool parse_ble_address(const std::string& text, std::uint8_t type, BleAddress& out);

// The standard GATT services and characteristics a bike sensor offers.
namespace ble_uuid {
inline constexpr std::uint16_t kHeartRateService = 0x180D;
inline constexpr std::uint16_t kCyclingSpeedCadenceService = 0x1816;
inline constexpr std::uint16_t kCyclingPowerService = 0x1818;
inline constexpr std::uint16_t kBatteryService = 0x180F;
inline constexpr std::uint16_t kHeartRateMeasurement = 0x2A37;
inline constexpr std::uint16_t kCscMeasurement = 0x2A5B;
inline constexpr std::uint16_t kCyclingPowerMeasurement = 0x2A63;
inline constexpr std::uint16_t kBatteryLevel = 0x2A19;
}  // namespace ble_uuid

// What the radio reports. The platform queues these from its own task; the sensor manager
// takes them on the main loop with poll().
struct BleEvent {
  enum class Kind {
    kAdvert,        // address, name (may be empty), services (16-bit, may be empty), rssi
    kConnected,     // address, conn: the link is up, discovery is running
    kReady,         // conn, services: notifications are on for these measurement characteristics
    kConnectFailed, // address: the attempt timed out or was refused
    kDisconnected,  // conn
    kNotify,        // conn, uuid (characteristic), data
  };
  Kind kind = Kind::kAdvert;
  BleAddress address;
  int conn = -1;
  std::string name;
  std::vector<std::uint16_t> services;
  int rssi = 0;
  std::uint16_t uuid = 0;
  std::vector<std::uint8_t> data;
};

// The central role of the Bluetooth radio, reduced to what bike sensors need. One connection
// attempt runs at a time. After kConnected the platform finds the measurement and battery
// characteristics, turns their notifications on, reads the battery level once (sent as a
// kNotify of kBatteryLevel) and then sends kReady.
class BleCentral {
 public:
  virtual ~BleCentral() = default;
  // False until the radio is up; commands before that are ignored.
  virtual bool ready() const = 0;
  // `active` asks for scan responses too, which carry most sensors' names (for pairing).
  virtual void start_scan(bool active) = 0;
  virtual void stop_scan() = 0;
  virtual bool scanning() const = 0;
  virtual void connect(const BleAddress& a) = 0;
  virtual void disconnect(int conn) = 0;
  // Moves the queued events into `out` (appending).
  virtual void poll(std::vector<BleEvent>& out) = 0;
};

}  // namespace hog
