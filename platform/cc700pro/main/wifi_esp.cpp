// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/cc700pro/main/wifi_esp.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"

namespace hog::cc700 {
namespace {

const char* const TAG = "wifi";
constexpr int kMaxRetries = 2;  // for a dropped or flaky join, not a wrong password
constexpr std::uint16_t kMaxScan = 24;

WifiFailure failure_of(std::uint8_t reason) {
  switch (reason) {
    case WIFI_REASON_AUTH_FAIL:
    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_MIC_FAILURE:
      return WifiFailure::kWrongPassword;
    case WIFI_REASON_NO_AP_FOUND:
      return WifiFailure::kNotFound;
    default:
      return WifiFailure::kOther;
  }
}

}  // namespace

bool EspWifiRadio::init() {
  if (initialised_) return true;
  esp_err_t err = esp_netif_init();
  if (err == ESP_OK) {
    err = esp_event_loop_create_default();
    if (err == ESP_ERR_INVALID_STATE) err = ESP_OK;  // already made by someone else
  }
  if (err == ESP_OK && esp_netif_create_default_wifi_sta() == nullptr) err = ESP_FAIL;
  if (err == ESP_OK) {
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    cfg.nvs_enable = 0;
    err = esp_wifi_init(&cfg);
  }
  if (err == ESP_OK) err = esp_wifi_set_storage(WIFI_STORAGE_RAM);
  if (err == ESP_OK) err = esp_wifi_set_mode(WIFI_MODE_STA);
  if (err == ESP_OK) {
    err = esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, this);
  }
  if (err == ESP_OK) {
    err = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, this);
  }
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Wi-Fi did not start: %s", esp_err_to_name(err));
    return false;
  }
  initialised_ = true;
  return true;
}

void EspWifiRadio::set_power(bool on) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (on == powered_) return;
  if (on && !init()) {
    link_ = WifiLink{WifiLinkState::kFailed, "", "", WifiFailure::kOther};
    return;
  }
  powered_ = on;
  scan_running_ = false;
  scan_wanted_ = false;
  scan_.reset();
  retries_ = 0;
  ignore_disconnect_ = false;
  if (on) {
    link_ = WifiLink{WifiLinkState::kIdle, "", "", WifiFailure::kNone};
    const esp_err_t err = esp_wifi_start();
    ESP_LOGI(TAG, "radio on: %s", esp_err_to_name(err));
  } else {
    link_ = WifiLink{};
    esp_wifi_stop();
    ESP_LOGI(TAG, "radio off");
  }
}

void EspWifiRadio::start_scan() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!powered_ || scan_running_) return;
  scan_.reset();
  if (link_.state == WifiLinkState::kConnecting) {
    scan_wanted_ = true;  // the radio cannot scan while joining; scan once that settles
    return;
  }
  const esp_err_t err = esp_wifi_scan_start(nullptr, false);
  if (err == ESP_OK) {
    scan_running_ = true;
  } else {
    ESP_LOGW(TAG, "scan: %s", esp_err_to_name(err));
    scan_wanted_ = true;
  }
}

std::optional<std::vector<WifiAp>> EspWifiRadio::take_scan() {
  bool retry = false;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (scan_) {
      auto out = std::move(scan_);
      scan_.reset();
      return out;
    }
    retry = scan_wanted_ && powered_ && link_.state != WifiLinkState::kConnecting;
    if (retry) scan_wanted_ = false;
  }
  if (retry) start_scan();
  return std::nullopt;
}

void EspWifiRadio::connect(const std::string& ssid, const std::string& password) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!powered_) return;
  if (link_.state == WifiLinkState::kConnected || link_.state == WifiLinkState::kConnecting) {
    // Leaving another network reports that network's name, which handle() ignores; leaving
    // this same one (to join it with a new password) has to be ignored by this flag.
    ignore_disconnect_ = link_.ssid == ssid;
    esp_wifi_disconnect();
  }
  if (scan_running_) {
    esp_wifi_scan_stop();
    scan_running_ = false;
    scan_wanted_ = true;
  }
  link_ = WifiLink{WifiLinkState::kConnecting, ssid, "", WifiFailure::kNone};
  retries_ = 0;
  wifi_config_t cfg{};
  std::memcpy(cfg.sta.ssid, ssid.data(), std::min(ssid.size(), sizeof cfg.sta.ssid));
  std::memcpy(cfg.sta.password, password.data(), std::min(password.size(), sizeof cfg.sta.password - 1));
  cfg.sta.threshold.authmode = password.empty() ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA2_PSK;
  cfg.sta.pmf_cfg.capable = true;
  cfg.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
  cfg.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
  cfg.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
  esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &cfg);
  if (err == ESP_OK) err = esp_wifi_connect();
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "join %s: %s", ssid.c_str(), esp_err_to_name(err));
    link_.state = WifiLinkState::kFailed;
    link_.failure = err == ESP_ERR_WIFI_PASSWORD ? WifiFailure::kWrongPassword : WifiFailure::kOther;
  }
}

void EspWifiRadio::disconnect() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!powered_) return;
  if (link_.state == WifiLinkState::kConnected || link_.state == WifiLinkState::kConnecting) {
    esp_wifi_disconnect();
  }
  ignore_disconnect_ = false;
  link_ = WifiLink{WifiLinkState::kIdle, "", "", WifiFailure::kNone};
}

WifiLink EspWifiRadio::link() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return link_;
}

void EspWifiRadio::on_event(void* self, const char* base, std::int32_t id, void* data) {
  static_cast<EspWifiRadio*>(self)->handle(base, id, data);
}

void EspWifiRadio::handle(const char* base, std::int32_t id, void* data) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!powered_) return;
  if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
    scan_running_ = false;
    std::uint16_t n = kMaxScan;
    std::vector<wifi_ap_record_t> recs(n);
    if (esp_wifi_scan_get_ap_records(&n, recs.data()) != ESP_OK) n = 0;
    std::vector<WifiAp> found;
    for (std::uint16_t i = 0; i < n; ++i) {
      const auto* raw = reinterpret_cast<const char*>(recs[i].ssid);
      found.push_back({std::string(raw, strnlen(raw, sizeof recs[i].ssid)), recs[i].rssi,
                       recs[i].authmode != WIFI_AUTH_OPEN});
    }
    ESP_LOGI(TAG, "scan found %u networks", static_cast<unsigned>(found.size()));
    scan_ = std::move(found);
  } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
    const auto* d = static_cast<const wifi_event_sta_disconnected_t*>(data);
    const std::string from(reinterpret_cast<const char*>(d->ssid), std::min<std::size_t>(d->ssid_len, sizeof d->ssid));
    if (link_.state == WifiLinkState::kIdle || from != link_.ssid) return;  // a network we left
    if (ignore_disconnect_) {
      ignore_disconnect_ = false;
      return;
    }
    ESP_LOGI(TAG, "left %s, reason %d", link_.ssid.c_str(), d->reason);
    const WifiFailure f = failure_of(d->reason);
    if (f != WifiFailure::kWrongPassword && retries_ < kMaxRetries) {
      ++retries_;
      link_.state = WifiLinkState::kConnecting;
      link_.ip.clear();
      esp_wifi_connect();
      return;
    }
    link_.state = WifiLinkState::kFailed;
    link_.failure = f;
    link_.ip.clear();
  } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
    const auto* d = static_cast<const ip_event_got_ip_t*>(data);
    char ip[16];
    std::snprintf(ip, sizeof ip, IPSTR, IP2STR(&d->ip_info.ip));
    link_.state = WifiLinkState::kConnected;
    link_.ip = ip;
    retries_ = 0;
    ESP_LOGI(TAG, "joined %s as %s", link_.ssid.c_str(), ip);
  }
}

}  // namespace hog::cc700
