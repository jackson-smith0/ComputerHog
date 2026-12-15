// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <mutex>

#include "hal/wifi_radio.hpp"

namespace hog::cc700 {

// The ESP32-S3's own Wi-Fi radio as a station. Nothing is kept in NVS (the vendor's NVS is left
// alone): the networks live in wifi.json, and the radio calibrates each time it starts.
class EspWifiRadio : public WifiRadio {
 public:
  EspWifiRadio() = default;
  EspWifiRadio(const EspWifiRadio&) = delete;
  EspWifiRadio& operator=(const EspWifiRadio&) = delete;

  void set_power(bool on) override;
  void start_scan() override;
  std::optional<std::vector<WifiAp>> take_scan() override;
  void connect(const std::string& ssid, const std::string& password) override;
  void disconnect() override;
  WifiLink link() const override;

 private:
  bool init();
  static void on_event(void* self, const char* base, std::int32_t id, void* data);
  void handle(const char* base, std::int32_t id, void* data);

  mutable std::mutex mutex_;
  bool initialised_ = false;
  bool powered_ = false;
  bool scan_running_ = false;
  bool scan_wanted_ = false;  // asked while the radio was busy joining
  std::optional<std::vector<WifiAp>> scan_;
  WifiLink link_;
  int retries_ = 0;
  bool ignore_disconnect_ = false;  // the next disconnect is one we asked for
};

}  // namespace hog::cc700
