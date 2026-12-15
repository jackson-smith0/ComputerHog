#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "hal/storage.hpp"
#include "hal/wifi_radio.hpp"

namespace hog {

struct SavedNetwork {
  std::string ssid;
  std::string password;
};

// Reads wifi.json; anything unreadable gives an empty list.
std::vector<SavedNetwork> parse_wifi_json(std::string_view json);
std::string write_wifi_json(const std::vector<SavedNetwork>& networks);

// The networks the rider has joined, kept in wifi.json (on the eMMC, next to settings.json),
// and the radio. The radio is on only while open(): the Wi-Fi and Updates pages open it, and
// leaving the settings closes it, so it never runs during a ride.
class WifiManager {
 public:
  static constexpr std::size_t kMaxSaved = 8;
  static constexpr const char* kFile = "wifi.json";

  // `storage` may be null: nothing is remembered across starts.
  WifiManager(WifiRadio& radio, Storage* storage);

  // Radio on and a scan; joins the strongest saved network the scan finds.
  void open();
  void close();
  bool is_open() const { return open_; }
  void rescan();
  // Joins and, once connected, remembers the network with this password.
  void join(const std::string& ssid, const std::string& password);
  void join_saved(const std::string& ssid);
  // Forgets the network and leaves it if joined.
  void forget(const std::string& ssid);
  // Picks up scan results and connection changes. True when anything shown changed.
  bool poll();

  bool scanning() const { return scanning_; }
  // The last scan, one entry per name, the joined network first, then saved ones, then by signal.
  const std::vector<WifiAp>& networks() const { return networks_; }
  bool is_saved(std::string_view ssid) const;
  const std::vector<SavedNetwork>& saved() const { return saved_; }
  WifiLink link() const { return radio_.link(); }
  // The network whose join failed last and why, until the next join.
  const std::string& failed_ssid() const { return failed_ssid_; }
  WifiFailure failure() const { return failure_; }

 private:
  void sort_networks();
  void remember(const std::string& ssid, const std::string& password);
  void save();
  void start_join(const std::string& ssid, const std::string& password);

  WifiRadio& radio_;
  Storage* storage_;
  std::vector<SavedNetwork> saved_;
  std::vector<WifiAp> networks_;
  bool open_ = false;
  bool scanning_ = false;
  bool auto_joined_ = false;
  bool pending_ = false;
  std::string pending_ssid_, pending_password_;
  std::string failed_ssid_;
  WifiFailure failure_ = WifiFailure::kNone;
  WifiLinkState last_state_ = WifiLinkState::kOff;
  std::string last_ssid_;
};

}  // namespace hog
