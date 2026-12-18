// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/cc700pro/main/http_client_esp.hpp"

#include <memory>
#include <string>

#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "platform/cc700pro/main/power.hpp"

namespace hog::cc700 {
namespace {

const char* const TAG = "http";
constexpr std::size_t kChunk = 8192;
// TLS (about 8 KB), then the XML route reader and FAT writes on top.
constexpr std::uint32_t kTaskStack = 16 * 1024;

struct ClientDeleter {
  void operator()(esp_http_client* c) const {
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
  }
};
using Client = std::unique_ptr<esp_http_client, ClientDeleter>;

void task_main(void* arg) {
  std::unique_ptr<std::function<void()>> work(static_cast<std::function<void()>*>(arg));
  {
    // TLS at the idle clock is slow: full speed while the work runs.
    const BoostScope boost(Boost::kSync);
    (*work)();
  }
  work.reset();
  ESP_LOGI(TAG, "background work done: %u bytes of stack to spare, internal heap %u KB, PSRAM %u KB",
           static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)),
           static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
           static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
  vTaskDelete(nullptr);
}

}  // namespace

HttpResponse EspHttpClient::send(const HttpRequest& req) {
  HttpResponse res;
  const bool post = req.method == "POST";
  esp_http_client_config_t cfg{};
  cfg.url = req.url.c_str();
  cfg.method = post ? HTTP_METHOD_POST : HTTP_METHOD_GET;
  cfg.crt_bundle_attach = esp_crt_bundle_attach;
  cfg.timeout_ms = 20000;
  cfg.buffer_size = 4096;
  cfg.buffer_size_tx = 2048;
  cfg.user_agent = "ComputerHog";
  cfg.disable_auto_redirect = true;
  Client c(esp_http_client_init(&cfg));
  if (!c) {
    res.error = "Out of memory";
    return res;
  }
  for (const auto& [name, value] : req.headers) esp_http_client_set_header(c.get(), name.c_str(), value.c_str());
  // No redirects: the relay never sends one, and following one would carry the
  // Authorization header to another host.
  const esp_err_t err = esp_http_client_open(c.get(), post ? static_cast<int>(req.body.size()) : 0);
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "open: %s", esp_err_to_name(err));
    res.error = "No connection";
    return res;
  }
  if (post && !req.body.empty() &&
      esp_http_client_write(c.get(), req.body.data(), static_cast<int>(req.body.size())) !=
          static_cast<int>(req.body.size())) {
    res.error = "Connection dropped";
    return res;
  }
  esp_http_client_fetch_headers(c.get());
  res.status = esp_http_client_get_status_code(c.get());
  // A 200 body may go straight to storage; error answers are short and kept for their text.
  const bool stream = req.on_body && res.status == 200;
  std::size_t got = 0;
  std::string chunk(kChunk, '\0');
  for (;;) {
    const int n = esp_http_client_read(c.get(), chunk.data(), static_cast<int>(chunk.size()));
    if (n < 0) {
      res.error = "Connection dropped";
      return res;
    }
    if (n == 0) break;
    got += static_cast<std::size_t>(n);
    if (got > req.max_bytes) {
      res.error = "Too large";
      return res;
    }
    if (stream) {
      if (!req.on_body(chunk.data(), static_cast<std::size_t>(n))) {
        res.error = "Could not save";
        return res;
      }
    } else {
      res.body.append(chunk.data(), static_cast<std::size_t>(n));
    }
  }
  if (!esp_http_client_is_complete_data_received(c.get())) {
    res.error = "Connection dropped";
    return res;
  }
  res.ok = true;
  return res;
}

bool run_in_background(std::function<void()> work) {
  auto* job = new std::function<void()>(std::move(work));
  if (xTaskCreatePinnedToCore(&task_main, "rwgps", kTaskStack, job, 1, nullptr, tskNO_AFFINITY) != pdPASS) {
    delete job;
    ESP_LOGE(TAG, "no memory for the background task");
    return false;
  }
  return true;
}

}  // namespace hog::cc700
