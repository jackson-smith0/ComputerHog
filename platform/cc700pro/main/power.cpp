// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/cc700pro/main/power.hpp"

#include "esp_err.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "sdkconfig.h"

namespace hog::cc700 {

namespace {

const char* const TAG = "power";
constexpr int kMinMhz = 80;

PowerMode g_mode{CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ, CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ};
esp_pm_lock_handle_t g_locks[static_cast<int>(Boost::kCount)] = {};
constexpr const char* kLockNames[] = {"map", "screen", "update", "usb_drive", "phone", "sync"};
static_assert(sizeof kLockNames / sizeof kLockNames[0] == static_cast<int>(Boost::kCount));

}  // namespace

PowerMode power_init(bool scale) {
  const int max = CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ;
  if (!scale) {
    ESP_LOGI(TAG, "clock fixed at %d MHz (power/fixed-240mhz)", max);
    return g_mode;
  }
  for (int i = 0; i < static_cast<int>(Boost::kCount); ++i) {
    if (esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, kLockNames[i], &g_locks[i]) != ESP_OK) {
      ESP_LOGE(TAG, "lock %s not created: clock stays at %d MHz", kLockNames[i], max);
      return g_mode;
    }
  }
  const esp_pm_config_t cfg{
      .max_freq_mhz = max, .min_freq_mhz = kMinMhz, .light_sleep_enable = false};
  const esp_err_t err = esp_pm_configure(&cfg);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "clock scaling not started (%s): %d MHz all the time", esp_err_to_name(err), max);
    return g_mode;
  }
  g_mode = PowerMode{max, kMinMhz};
  ESP_LOGI(TAG, "clock %d MHz when busy, %d MHz when idle", max, kMinMhz);
  return g_mode;
}

const PowerMode& power_mode() { return g_mode; }

void boost_begin(Boost b) {
  if (g_mode.min_mhz == g_mode.max_mhz) return;
  esp_pm_lock_acquire(g_locks[static_cast<int>(b)]);
}

void boost_end(Boost b) {
  if (g_mode.min_mhz == g_mode.max_mhz) return;
  esp_pm_lock_release(g_locks[static_cast<int>(b)]);
}

}  // namespace hog::cc700
