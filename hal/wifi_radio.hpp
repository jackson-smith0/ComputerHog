#pragma once

#include <optional>
#include <string>
#include <vector>

namespace hog {

// A network seen in a scan.
struct WifiAp {
  std::string ssid;
  int rssi = -100;  // dBm
  bool secured = true;
};

enum class WifiLinkState { kOff, kIdle, kConnecting, kConnected, kFailed };
enum class WifiFailure { kNone, kWrongPassword, kNotFound, kOther };

struct WifiLink {
  WifiLinkState state = WifiLinkState::kOff;
  std::string ssid;  // the network joined or being joined
  std::string ip;    // when connected, "192.168.1.23"
  WifiFailure failure = WifiFailure::kNone;  // when failed
};

// The Wi-Fi radio, as a station. The firmware drives the ESP32-S3's radio; the simulator and
// tests use FakeWifiRadio. Calls return at once; results are picked up by polling.
class WifiRadio {
 public:
  virtual ~WifiRadio() = default;
  // Off saves power and drops any connection.
  virtual void set_power(bool on) = 0;
  virtual void start_scan() = 0;
  // The networks found, once, when a scan has finished; nothing while it runs.
  virtual std::optional<std::vector<WifiAp>> take_scan() = 0;
  // Leaves any network joined first and reports kConnecting for `ssid` at once. An empty
  // password joins an open network.
  virtual void connect(const std::string& ssid, const std::string& password) = 0;
  virtual void disconnect() = 0;
  virtual WifiLink link() const = 0;
};

}  // namespace hog
