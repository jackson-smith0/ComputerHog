// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <atomic>
#include <mutex>

#include "core/update/release_info.hpp"
#include "esp_http_server.h"
#include "hal/updater.hpp"

namespace hog::cc700 {

// Call first thing at start. If the firmware running was just installed and keeps resetting
// before it confirms itself, this sets the previous firmware to start and restarts into it.
void ota_boot_guard();
// Call once the firmware has shown it works (screens up and running for a few seconds): an
// installed update is then kept.
void ota_confirm();

// TCP port for pushes from tools/ota/push.py, and the UDP port it finds the unit on.
inline constexpr int kPushPort = 8032;
inline constexpr int kDiscoveryPort = 8033;

// Firmware updates over Wi-Fi, into the OTA slot that is not running. Every image must be
// signed with the key whose public half is built in (platform/cc700pro/main/update_key.pub.pem),
// must pass ESP-IDF's image check and must be a ComputerHog image before it is set to start.
// The vendor bootloader is left as it is; ota_boot_guard() and ota_confirm() give the rollback.
class OtaUpdater : public Updater {
 public:
  OtaUpdater();
  ~OtaUpdater() override;
  OtaUpdater(const OtaUpdater&) = delete;
  OtaUpdater& operator=(const OtaUpdater&) = delete;

  std::string running_version() const override;
  void check() override;
  void install() override;
  void listen(bool on) override;
  void restart() override;
  void cancel() override;
  UpdateStatus status() const override;

 private:
  void set(UpdateStage stage, std::string version = "", std::string message = "");
  void set_percent(int pct);
  bool start_job(UpdateStage stage, void (*task)(void*));
  static void check_task(void* self);
  static void install_task(void* self);
  void run_check();
  void run_install();
  static esp_err_t on_update(httpd_req_t* req);
  static esp_err_t on_info(httpd_req_t* req);
  esp_err_t receive(httpd_req_t* req);
  static void discovery_task(void* self);
  void stop_listening();

  mutable std::mutex mutex_;
  UpdateStatus status_;
  ReleaseInfo release_;
  httpd_handle_t server_ = nullptr;
  std::atomic<bool> discovery_run_{false};
  std::atomic<bool> cancel_{false};
  std::atomic<bool> discovery_alive_{false};
};

}  // namespace hog::cc700
