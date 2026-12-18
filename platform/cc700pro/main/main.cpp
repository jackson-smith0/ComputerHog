// SPDX-License-Identifier: GPL-3.0-or-later
// Firmware entry for the Geoid CC700 Pro: starts the c606-oss board drivers (board/) and runs
// ComputerHog's ride engine, recorder and screens on them, the way platform/sim/main.cpp runs
// them on SDL.

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#include <sys/stat.h>

#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

// The c606-oss headers have no extern "C" of their own. The ESP-IDF headers they include come
// first, outside the block, because some of them declare C++ overloads.
#include "driver/sdmmc_host.h"
#include "esp_err.h"
#include "esp_lcd_panel_io.h"
extern "C" {
#include "backlight.h"
#include "board.h"
#include "gps.h"
#include "lcd.h"
#include "nrf_link.h"
#include "sdcard.h"
#include "touch.h"
#include "usb_msc.h"
#include "ui_port.h"
}

#include "core/map/map_bench.hpp"
#include "core/map/map_library.hpp"
#include "core/map/map_memory.hpp"
#include "core/nav/route_library.hpp"
#include "core/net/wifi_manager.hpp"
#include "core/power/power_log.hpp"
#include "core/record/recorder.hpp"
#include "core/ride/ride_engine.hpp"
#include "core/sensors/sensor_manager.hpp"
#include "core/settings/settings_file.hpp"
#include "core/transfer/phone_link.hpp"
#include "core/transfer/phone_pairing.hpp"
#include "core/transfer/ride_index.hpp"
#include "hal/buzzer.hpp"
#include "hal/mem_storage.hpp"
#include "platform/cc700pro/main/ble_nimble.hpp"
#include "platform/cc700pro/main/ble_phone.hpp"
#include "platform/cc700pro/main/buzzer_sounds.hpp"
#include "platform/cc700pro/main/device_inputs.hpp"
#include "platform/cc700pro/main/fat_storage.hpp"
#include "platform/cc700pro/main/http_client_esp.hpp"
#include "platform/cc700pro/main/ota_updater.hpp"
#include "platform/cc700pro/main/power.hpp"
#include "platform/cc700pro/main/wifi_esp.hpp"
#include "ui/app.hpp"
#include "ui/config_checks.hpp"
#include "ui/layout.hpp"
#include "ui/map_layer.hpp"
#include "ui/pages_file.hpp"
#include "ui/splash_screen.hpp"

namespace {

const char* const TAG = "hog";
// Everything ComputerHog writes lives in this folder of the eMMC; the vendor's files stay as
// they are.
constexpr const char* kDataDir = SD_MOUNT_POINT "/computerhog";

hog::Millis now_ms() { return esp_timer_get_time() / 1000; }

// Helper chip frames arrive on the link task; the main task takes them from this queue.
QueueHandle_t g_frames;
hog::cc700::WallClock g_clock;

void on_frame(const std::uint8_t* f, std::size_t len, void*) {
  const hog::cc700::HelperFrame h = hog::cc700::decode_helper_frame({f, len});
  if (h.kind != hog::cc700::HelperFrame::Kind::kOther) xQueueSend(g_frames, &h, 0);
}

hog::RideEngine* g_engine = nullptr;
// The clock the screen shows (GNSS or the adjusted unit clock, see RideEngine), as of its last
// tick; before the engine exists, GNSS or the unit clock as they are.
std::optional<std::int64_t> wall_utc() {
  if (g_engine != nullptr && g_engine->snapshot().utc_s) return g_engine->snapshot().utc_s;
  return g_clock.now(now_ms());
}

// Plays sound steps on the helper chip's buzzer from a task of its own, so the waits between
// sounds never hold the main loop. A step with a sound past kLastSound only logs its label.
class SoundPlayer {
 public:
  bool start() {
    steps_ = xQueueCreate(kQueue, sizeof(hog::cc700::SoundStep));
    return steps_ != nullptr &&
           xTaskCreatePinnedToCore(&SoundPlayer::loop, "sound", 3 * 1024, this, 2, nullptr, tskNO_AFFINITY) == pdPASS;
  }
  bool play(const hog::cc700::SoundStep& s) { return steps_ != nullptr && xQueueSend(steps_, &s, 0) == pdTRUE; }

 private:
  static constexpr UBaseType_t kQueue = 64;
  static void loop(void* self) {
    auto* p = static_cast<SoundPlayer*>(self);
    hog::cc700::SoundStep s;
    for (;;) {
      if (xQueueReceive(p->steps_, &s, portMAX_DELAY) != pdTRUE) continue;
      if (s.label != nullptr) ESP_LOGI("sound", "%s", s.label);
      if (s.sound <= hog::cc700::kLastSound) {
        const auto payload = hog::cc700::buzzer_payload(s.sound);
        nrf_link_send(NRF_TYPE_SET, NRF_CMD_SYS, payload.data(), payload.size());
      }
      vTaskDelay(pdMS_TO_TICKS(s.wait_ms));
    }
  }
  QueueHandle_t steps_ = nullptr;
};
SoundPlayer g_sounds;

// Ride sounds on the helper chip's buzzer (buzzer_sounds.cpp has what each one plays).
class NrfBuzzer : public hog::Buzzer {
 public:
  void play(hog::Sound s) override {
    ESP_LOGI("sound", "%s", hog::sound_name(s));
    for (const hog::cc700::SoundStep& st : hog::cc700::steps_for(s)) {
      if (!g_sounds.play(st)) ESP_LOGW("sound", "sound queue full, dropped");
    }
  }
};

hog::cc700::NmeaState nmea_state(const gps_fix_t& g) {
  hog::cc700::NmeaState s;
  s.valid = g.valid;
  s.fix_quality = g.fix_quality;
  s.sats_used = g.sats_used;
  s.hdop = g.hdop;
  s.lat = g.lat;
  s.lon = g.lon;
  s.alt_m = g.alt_m;
  s.speed_kmh = g.speed_kmh;
  s.course_deg = g.course_deg;
  s.hh = g.hh;
  s.mm = g.mm;
  s.ss = g.ss;
  s.day = g.day;
  s.mon = g.mon;
  s.year2 = g.year;
  return s;
}

std::string text_of(hog::Storage& st, const char* path) {
  const auto bytes = st.read(path);
  return bytes ? std::string(bytes->begin(), bytes->end()) : std::string();
}

class PanelBacklight : public hog::Backlight {
 public:
  // 0 is display sleep: the panel stops driving its pixels too (DISPOFF keeps the picture in
  // its memory, so DISPON brings it straight back).
  void set_pct(int pct) override {
    if (pct <= 0) {
      backlight_set(0);
      lcd_display_on(false);
      panel_on_ = false;
      return;
    }
    if (!panel_on_) {
      lcd_display_on(true);
      panel_on_ = true;
    }
    backlight_set(static_cast<std::uint8_t>(pct));
  }

 private:
  bool panel_on_ = true;
};

void switch_off() {
  ESP_LOGI(TAG, "switching off");
  backlight_set(0);
  lcd_display_on(false);
  vTaskDelay(pdMS_TO_TICKS(100));
  nrf_link_send_power_off();  // the helper chip cuts our power
  for (;;) vTaskDelay(portMAX_DELAY);
}

// Every street redraw on the map page, with how long it took (the PR 21 timing check).
// Draws the street map on a task of its own, so the screen, keys and ride logic never wait for
// it (ui/map_layer.hpp). Below the LVGL task's priority, on either core.
class MapTask final : public hog::MapWorker {
 public:
  bool start() {
    jobs_ = xQueueCreate(1, sizeof(Job));
    return jobs_ != nullptr &&
           xTaskCreatePinnedToCore(&MapTask::loop, "map", kStack, this, 1, &task_, tskNO_AFFINITY) == pdPASS;
  }
  bool run(void (*job)(void*), void* ctx) override {
    const Job j{job, ctx};
    return task_ != nullptr && xQueueSend(jobs_, &j, 0) == pdTRUE;
  }
  // Bytes of stack never used so far, to check kStack against real maps.
  unsigned stack_left() const { return task_ ? uxTaskGetStackHighWaterMark(task_) : 0; }

 private:
  static constexpr std::uint32_t kStack = 12 * 1024;
  struct Job {
    void (*fn)(void*);
    void* ctx;
  };
  static void loop(void* self) {
    auto* t = static_cast<MapTask*>(self);
    Job j;
    for (;;) {
      if (xQueueReceive(t->jobs_, &j, portMAX_DELAY) != pdTRUE) continue;
      const hog::cc700::BoostScope fast(hog::cc700::Boost::kMap);  // cold redraws are CPU bound
      j.fn(j.ctx);
    }
  }
  QueueHandle_t jobs_ = nullptr;
  TaskHandle_t task_ = nullptr;
};
MapTask g_map_task;

// Street redraws since the last power log line, and the time they took.
std::atomic<std::uint32_t> g_map_redraws{0};
std::atomic<std::uint32_t> g_map_busy_us{0};

void log_map_render(const hog::MapRenderStats& st, std::uint32_t us) {
  g_map_redraws.fetch_add(1, std::memory_order_relaxed);
  g_map_busy_us.fetch_add(us, std::memory_order_relaxed);
  ESP_LOGI("map", "redraw %lu ms: %lu ways, %lu drawn, %lu points; map task stack left %u B",
           static_cast<unsigned long>(us / 1000), static_cast<unsigned long>(st.ways),
           static_cast<unsigned long>(st.drawn), static_cast<unsigned long>(st.points),
           g_map_task.stack_left());
}

// With a file named "benchmark" in computerhog/maps, times the street map on fixed
// Massachusetts views at boot and logs the results (core/map/map_bench.hpp).
void run_map_benchmark_if_asked(hog::MapLibrary& maps, const std::string& maps_dir) {
  struct stat st{};
  if (maps.size() == 0 || stat((maps_dir + "/benchmark").c_str(), &st) != 0) return;
  ESP_LOGI("map", "benchmark: %u map(s), first %s", static_cast<unsigned>(maps.size()), maps.name(0).c_str());
  std::uint32_t worst = 0;
  hog::run_map_bench(
      maps, hog::map_bench_views(), [] { return static_cast<std::uint64_t>(esp_timer_get_time()); },
      [&worst](const hog::MapBenchResult& r) {
        worst = std::max({worst, r.cold_us, r.warm_us});
        ESP_LOGI("map", "benchmark %-24s cold %4lu ms, warm %4lu ms: %lu ways, %lu drawn, %lu points",
                 r.view->name, static_cast<unsigned long>(r.cold_us / 1000),
                 static_cast<unsigned long>(r.warm_us / 1000), static_cast<unsigned long>(r.stats.ways),
                 static_cast<unsigned long>(r.stats.drawn), static_cast<unsigned long>(r.stats.points));
      });
  ESP_LOGI("map", "benchmark done: worst %lu ms; free PSRAM %u KB, internal %u KB",
           static_cast<unsigned long>(worst / 1000),
           static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
           static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
}

const char* ride_state_name(hog::RideTimer::State s) {
  using S = hog::RideTimer::State;
  switch (s) {
    case S::kIdle:
      return "idle";
    case S::kRunning:
      return "running";
    case S::kAutoPaused:
      return "autopaused";
    case S::kPaused:
      return "paused";
    case S::kStopped:
      return "stopped";
  }
  return "";
}

void render_begin() { hog::cc700::boost_begin(hog::cc700::Boost::kScreen); }
void render_end() { hog::cc700::boost_end(hog::cc700::Boost::kScreen); }

}  // namespace

extern "C" void app_main(void) {
  // Before anything else: a just-installed update that keeps resetting goes back to the
  // previous firmware here.
  hog::cc700::ota_boot_guard();
#if HOG_TEST_CRASH
  ESP_LOGE(TAG, "HOG_TEST_CRASH build: crashing on purpose to test the rollback");
  vTaskDelay(pdMS_TO_TICKS(500));
  abort();
#endif
  ESP_LOGI(TAG, "heap: internal %u KB, psram %u KB",
           static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
           static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));

  // After a crash in USB drive mode the USB port may still be routed to TinyUSB: give it back
  // to the USB serial console (c606-oss does the same at boot).
  usb_phy_route_to_serial_jtag();
  ESP_ERROR_CHECK(backlight_init());
  ESP_ERROR_CHECK(lcd_init());
  touch_init();  // optional: logs and carries on without touch
  ESP_ERROR_CHECK(ui_port_init());

  g_frames = xQueueCreate(32, sizeof(hog::cc700::HelperFrame));
  ESP_ERROR_CHECK(nrf_link_init(on_frame, nullptr));
  ESP_ERROR_CHECK(gps_init(nullptr, nullptr));

  std::unique_ptr<hog::Storage> storage;
  static hog::MapLibrary maps;
  const bool emmc = sdcard_mount() == ESP_OK;
  if (emmc) {
    storage = std::make_unique<hog::FatStorage>(kDataDir);
  } else {
    ESP_LOGW(TAG, "no eMMC: rides are kept in memory only");
    storage = std::make_unique<hog::MemStorage>();
  }

  // CPU clock scaling (power.hpp), unless computerhog/power/fixed-240mhz exists: that file keeps
  // the old full speed all the time, to compare battery life on the same firmware.
  const hog::cc700::PowerMode power =
      hog::cc700::power_init(!storage->exists("power/fixed-240mhz"));
  ui_lock();
  ui_port_set_render_hooks(&render_begin, &render_end);
  ui_unlock();
  // Battery, charger and what the unit is doing, a line a minute (core/power/power_log.hpp).
  hog::PowerLog power_log{*storage};
  if (emmc && power_log.start()) ESP_LOGI(TAG, "power log: %s", power_log.path().c_str());

  const hog::SettingsLoad settings = hog::parse_settings_json(text_of(*storage, "settings.json"));
  for (const std::string& e : settings.errors) ESP_LOGW(TAG, "settings.json: %s", e.c_str());
  const hog::ThemeMode theme = settings.settings.dark_theme ? hog::ThemeMode::kDark : hog::ThemeMode::kLight;

  // The startup screen (Sir Loin waving) goes up as soon as the theme is known, and the light
  // comes on with it. It waves at least once; the main loop swaps it for the home screen.
  ui_lock();
  auto splash = std::make_unique<hog::SplashScreen>(theme, esp_app_get_description()->version);
  lv_screen_load(splash->root());
  splash->play();
  ui_unlock();
  vTaskDelay(pdMS_TO_TICKS(100));  // let the first frame reach the panel before the light comes on
  PanelBacklight backlight;
  backlight.set_pct(settings.settings.brightness_pct);

  if (emmc) {
    // Street maps: Mapsforge .map files in computerhog/maps, drawn under the route.
    // Decoded map tiles live in PSRAM, keeping internal RAM for Wi-Fi and Bluetooth.
    hog::set_map_memory({[](std::size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM); },
                         [](void* p) { heap_caps_free(p); }});
    const std::string maps_dir = std::string(kDataDir) + "/" + hog::MapLibrary::kDir;
    const std::size_t n = maps.open_dir(maps_dir);
    ESP_LOGI(TAG, "%u street map(s) in %s", static_cast<unsigned>(n), maps_dir.c_str());
    if (n > 0) hog::set_map_source(&maps);
    hog::set_map_render_log(&log_map_render);
    {
      const hog::cc700::BoostScope fast(hog::cc700::Boost::kMap);
      run_map_benchmark_if_asked(maps, maps_dir);
    }
    if (g_map_task.start()) {
      hog::set_map_worker(&g_map_task);
    } else {
      ESP_LOGW(TAG, "map task not started: streets are drawn in the UI loop");
    }
  }

  const std::string pages_text = text_of(*storage, "pages.json");
  std::vector<hog::PageLayout> pages = hog::default_pages();
  std::vector<hog::PageConfig> page_configs;  // hidden pages too, for editing on the device
  if (!pages_text.empty()) {
    hog::PagesLoad load = hog::parse_pages_json(pages_text);
    for (const std::string& e : load.errors) ESP_LOGW(TAG, "pages.json: %s", e.c_str());
    pages = std::move(load.pages);
    page_configs = std::move(load.configs);
  }

  hog::Recorder recorder{*storage, wall_utc};
  hog::RideIndex index{*storage};
  recorder.set_on_saved([&index](std::string_view path, std::span<const std::uint8_t> file) {
    index.add(hog::describe_ride_bytes(path, file));
  });
  if (auto p = recorder.recover()) ESP_LOGI(TAG, "recovered an unfinished ride: %s", p->c_str());

  hog::RideEngine engine{settings.settings.profile};
  // Bluetooth sensors: paired ones (sensors.json) are connected whenever they are heard.
  hog::cc700::NimbleCentral radio;
  hog::SensorManager sensors{radio, storage.get(), engine};
  for (const std::string& e : sensors.load()) ESP_LOGW(TAG, "sensors.json: %s", e.c_str());
  ESP_LOGI(TAG, "%u sensor(s) paired; heap after Bluetooth: internal %u KB",
           static_cast<unsigned>(sensors.paired_count()),
           static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
  if (!g_sounds.start()) ESP_LOGE(TAG, "sound task not started: no sounds");
  NrfBuzzer buzzer;
  hog::RouteLibrary routes{*storage};
  ui_lock();
  hog::App app{engine,
               theme,
               settings.settings.utc_offset_min,
               std::move(pages),
               &recorder,
               &buzzer,
               &routes};
  app.set_time_settings(hog::device_settings_of(settings.settings));
  if (!page_configs.empty()) app.set_page_configs(std::move(page_configs));
  // Pages edited on the device (ride menu > Edit this screen, Settings > Data screens).
  app.set_on_pages_changed([&storage](const std::vector<hog::PageConfig>& configs) {
    const std::string text = hog::write_pages_json(configs);
    storage->write_atomic("pages.json", std::vector<std::uint8_t>(text.begin(), text.end()));
  });
  g_engine = &engine;  // ride files take their times from the same clock as the screen
  app.set_on_settings_changed([&storage](const hog::DeviceSettings& d) {
    const std::string original = text_of(*storage, "settings.json");
    if (const auto text = hog::set_device_settings_in_json(original, d)) {
      storage->write_atomic("settings.json", std::vector<std::uint8_t>(text->begin(), text->end()));
    } else {
      ESP_LOGW(TAG, "settings.json has errors: not saving the display settings over it");
    }
  });
  app.set_sensors(&sensors);
  // The phone link: the phone page sends routes, settings and pages and pulls rides over
  // Bluetooth, once paired (Settings > Phone). Paired phones are in phones.json.
  hog::PhonePairing phones{storage.get(), [] { return esp_random(); }};
  for (const std::string& e : phones.load()) ESP_LOGW(TAG, "phones.json: %s", e.c_str());
  hog::cc700::NimblePhoneRadio phone_radio;
  hog::PhoneLink phone{phone_radio, *storage, routes, index, hog::device_config_checks(), &phones};
  app.set_phone(&phones, &phone, [&phone_radio] { return phone_radio.name(); });
  // Wi-Fi is off until the Wi-Fi or Updates page opens it.
  hog::cc700::EspWifiRadio wifi_radio;
  hog::WifiManager wifi{wifi_radio, storage.get()};
  hog::cc700::OtaUpdater updater;
  ESP_LOGI(TAG, "firmware %s", updater.running_version().c_str());
  app.set_wireless(&wifi, &updater);
  // Routes > Sync Ride with GPS: pinned routes come down over Wi-Fi through the rider's relay,
  // on a task of its own so the screen keeps going.
  hog::cc700::EspHttpClient http;
  hog::RwgpsSync rwgps{http, *storage, routes};
  storage->remove(hog::RwgpsSync::kPartPath);  // left by a sync cut short (power, restart)
  // A route file is read whole and parsed into points: about three times its size, in one
  // block for the file, must be free in PSRAM.
  rwgps.set_fits_in_memory([](std::size_t bytes) {
    const std::size_t block = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
    const std::size_t total = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    const bool ok = block > bytes + 256 * 1024 && total > 3 * bytes + 512 * 1024;
    if (!ok) ESP_LOGW(TAG, "route file of %u bytes skipped: PSRAM free %u, largest block %u",
                      static_cast<unsigned>(bytes), static_cast<unsigned>(total), static_cast<unsigned>(block));
    return ok;
  });
  app.set_route_sync(&rwgps, [&rwgps](std::function<void()> work) {
    if (!hog::cc700::run_in_background(std::move(work))) {
      hog::RwgpsStatus s;
      s.stage = hog::RwgpsStatus::Stage::kFailed;
      s.message = "Out of memory";
      rwgps.show(s);
    }
  });
  if (emmc) {
    // Settings > USB drive: the eMMC becomes a USB disk for copying maps; Done restarts.
    app.set_usb_drive(
        [] {
          // Full speed until the restart that ends USB drive mode.
          hog::cc700::boost_begin(hog::cc700::Boost::kUsbDrive);
          hog::map_wait_idle();  // no drawing may be reading the maps (the UI lock keeps new ones out)
          maps.close_files();    // nothing may stay open on the FAT that the computer takes over
          const esp_err_t err = usb_msc_enter();
          if (err == ESP_OK) return true;
          ESP_LOGW(TAG, "USB drive mode failed: %s", esp_err_to_name(err));
          hog::cc700::boost_end(hog::cc700::Boost::kUsbDrive);
          if (sdcard_mount() != ESP_OK)
            ESP_LOGE(TAG, "eMMC not mounted again after the failed USB drive mode");
          return false;
        },
        [] { usb_msc_leave_and_restart(); });
  }
  app.show_home();
  lv_screen_load(splash->root());  // the app loads its own screens: the startup screen stays up
  app.set_backlight(&backlight, settings.settings.brightness_pct);
  ui_unlock();

  hog::cc700::KeyTranslator keys;
  bool helper_alive = false;
  bool rtc_seen = false;
  bool phone_boost = false;  // Boost::kPhone held
  int charge_status = -1;  // none seen yet
  std::optional<int> battery_mv;
  bool log_now = false;  // a power log line at once (the charger came or went)
  bool queried = false;
  hog::Millis last_power_on = -1000;
  hog::Millis next_tick = now_ms();
  // A newly installed firmware keeps itself once its screens have run this long.
  const hog::Millis confirm_at = now_ms() + 5000;
  bool confirmed = false;
  std::uint32_t last_sentences = 0;
#if HOG_TEST_SOUNDS
  // The sound scan starts a few seconds after the helper chip answers, once per start.
  hog::Millis helper_alive_at = -1;
  bool scan_started = false;
#endif

  for (;;) {
    const hog::Millis now = now_ms();

    // c606-oss main.c (the vendor boot): SendQuerySlaveModeCmd once, then SendPowerOnCmd every
    // second until the helper chip answers, otherwise it switches the ESP32 off again.
    if (!helper_alive && now - last_power_on >= 1000) {
      if (!queried) {
        queried = true;
        const std::uint8_t query[8] = {0x24, 0x01, 0xFF, 0xFF, 0x00, 0xFF, 0xFF, 0xFF};
        nrf_link_send(NRF_TYPE_SET, 0x01, query, sizeof query);
        vTaskDelay(pdMS_TO_TICKS(50));
      }
      last_power_on = now;
      nrf_link_send_power_on();
      nrf_link_send_gps_power(NRF_GPS_ON);
    }

    // Taps run in the LVGL task and can start, pause, save or discard the ride, so everything
    // below that touches the engine, the clock or the app holds the UI lock (it is recursive).
    ui_lock();
    if (splash && splash->loops_done() >= 1) {
      app.show_home();
      splash.reset();
      ESP_LOGI(TAG, "startup screen done after %lld ms", static_cast<long long>(now));
    }
    hog::cc700::HelperFrame h;
    while (xQueueReceive(g_frames, &h, 0) == pdTRUE) {
      using K = hog::cc700::HelperFrame::Kind;
      switch (h.kind) {
        case K::kKey:
          ESP_LOGI(TAG, "key %d event %d", h.key, h.key_event);
          // Presses while the startup screen is up are dropped: it has nothing to press.
          if (auto ev = keys.on_event(h.key, h.key_event, now); ev && !splash) app.handle(*ev, now);
          break;
        case K::kBattery:
          engine.set_battery_pct(h.battery_pct);
          battery_mv = h.battery_mv;
          break;
        case K::kBaro: engine.on_baro({now, h.pressure_pa, h.temp_c}); break;
        case K::kRtc:
          if (!rtc_seen) {
            const std::uint8_t* r = h.rtc_raw;
            ESP_LOGI(TAG, "helper chip RTC: raw %02x %02x %02x %02x %02x %02x, %lld (unix s)%s",
                     r[0], r[1], r[2], r[3], r[4], r[5], static_cast<long long>(h.rtc_unix_s),
                     h.rtc_valid && hog::cc700::rtc_plausible(h.rtc_unix_s) ? ""
                                                                            : ", not set, ignored");
            rtc_seen = true;
          }
          if (h.rtc_valid && hog::cc700::rtc_plausible(h.rtc_unix_s)) {
            g_clock.set_from_rtc(h.rtc_unix_s, now);
            engine.set_clock(h.rtc_unix_s, now);
          }
          break;
        case K::kChargeStatus:
          if (h.charge_status != charge_status) {
            ESP_LOGI(TAG, "helper chip charge status: %d", h.charge_status);
            log_now = log_now || charge_status >= 0;
            charge_status = h.charge_status;
            engine.set_charging(hog::cc700::charging_from_status(charge_status));
          }
          break;
        case K::kPowerAck:
          if (!helper_alive) ESP_LOGI(TAG, "helper chip answered the power-on command");
          helper_alive = true;
#if HOG_TEST_SOUNDS
          if (helper_alive_at < 0) helper_alive_at = now;
#endif
          break;
        case K::kOther: break;
      }
    }

    sensors.poll(now);
    // In USB drive mode the computer has the eMMC: the phone link leaves it alone.
    if (!usb_msc_active()) {
      const hog::PhoneLink::Result r = phone.poll(now);
      // A phone connected keeps the CPU at full speed: with the display dark nothing else does,
      // and every frame it writes lands in a file on the eMMC from this loop.
      if (phone.connected() != phone_boost) {
        phone_boost = phone.connected();
        if (phone_boost) {
          hog::cc700::boost_begin(hog::cc700::Boost::kPhone);
        } else {
          hog::cc700::boost_end(hog::cc700::Boost::kPhone);
        }
      }
      if (r.paired) {
        ESP_LOGI(TAG, "paired with %s", r.paired->c_str());
        app.phone_paired(*r.paired);
      }
      if (r.received) {
        ESP_LOGI(TAG, "received %s from the phone", r.received->c_str());
        if (*r.received == "pages.json") {
          app.pages_received(hog::parse_pages_json(text_of(*storage, "pages.json")).configs, now);
        } else if (*r.received == "settings.json" || *r.received == hog::RwgpsSync::kAccountFile) {
          app.config_received(*r.received, now);
        } else {
          app.route_received(*r.received);
        }
      }
      if (!r.synced.empty()) app.rides_synced(r.synced, now);
    }

#if HOG_TEST_SOUNDS
    if (!scan_started && helper_alive_at >= 0 && now - helper_alive_at >= 5000) {
      scan_started = true;
      const std::vector<hog::cc700::SoundStep> steps = hog::cc700::sound_scan_steps();
      long total_ms = 0;
      for (const auto& st : steps) total_ms += st.wait_ms;
      ESP_LOGI("sound", "HOG_TEST_SOUNDS build: sound scan starts, %u steps, about %ld s",
               static_cast<unsigned>(steps.size()), total_ms / 1000);
      bool queued = true;
      for (const auto& st : steps) queued = queued && g_sounds.play(st);
      queued = queued && g_sounds.play({0xFF, 0, "sound scan finished"});
      if (!queued) ESP_LOGE("sound", "sound scan could not be queued");
    }
#endif

    // Holding Power asks "Turn off?"; the app says when the rider confirmed (a ride open is
    // saved first).
    if (app.power_off_requested()) switch_off();

    if (!confirmed && now >= confirm_at) {
      confirmed = true;
      hog::cc700::ota_confirm();
    }

    if (now >= next_tick) {
      next_tick += 1000;
      gps_fix_t g;
      gps_get(&g);
      if (g.sentences != last_sentences) {
        last_sentences = g.sentences;
        const hog::GnssFix fix = hog::cc700::to_gnss_fix(nmea_state(g), now);
        if (fix.utc_s && fix.valid) g_clock.set_from_gps(*fix.utc_s, now);
        engine.on_gnss(fix);
      }
      engine.tick(now);
      app.tick(now);

      const hog::RideSnapshot& snap = engine.snapshot();
      hog::BatterySample ps;
      ps.uptime_ms = now;
      ps.utc_s = snap.utc_s;
      ps.battery_mv = battery_mv;
      ps.battery_pct = snap.battery_pct;
      ps.charge_status = charge_status;
      ps.charging = snap.charging;
      ps.ride = ride_state_name(snap.state);
      ps.screen_on = !app.asleep();
      ps.brightness_pct = app.brightness_pct();
      ps.cpu_max_mhz = power.max_mhz;
      ps.cpu_min_mhz = power.min_mhz;
      ps.gnss_fix = snap.gps_fix;
      ps.sats = g.sats_used;
      ps.wifi_on = wifi.is_open();
      ps.ble_links = static_cast<int>(sensors.connected_count());
      ps.map_redraws = g_map_redraws.load(std::memory_order_relaxed);
      ps.map_busy_ms = g_map_busy_us.load(std::memory_order_relaxed) / 1000;
      ps.free_internal_kb =
          static_cast<std::uint32_t>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024);
      ps.min_free_internal_kb =
          static_cast<std::uint32_t>(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024);
      ps.free_psram_kb =
          static_cast<std::uint32_t>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024);
      // In USB drive mode the computer has the eMMC: nothing is written to it.
      if (!usb_msc_active() && power_log.maybe_add(ps, log_now)) {
        g_map_redraws.fetch_sub(ps.map_redraws, std::memory_order_relaxed);
        g_map_busy_us.fetch_sub(ps.map_busy_ms * 1000, std::memory_order_relaxed);
        ESP_LOGI("power", "%s battery %d mV %d%%, charge status %d, %s, screen %s, %d sats",
                 power_log.path().c_str(), battery_mv.value_or(-1), snap.battery_pct.value_or(-1),
                 charge_status, ps.ride, ps.screen_on ? "on" : "off", ps.sats);
      }
      log_now = false;
    }
    ui_unlock();
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}
