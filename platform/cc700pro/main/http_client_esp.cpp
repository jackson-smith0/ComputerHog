// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/cc700pro/main/http_client_esp.hpp"

#include <memory>
#include <string>

#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace hog::cc700 {
namespace {

const char* const TAG = "http";
constexpr int kMaxRedirects = 5;
constexpr std::size_t kChunk = 2048;
constexpr std::uint32_t kTaskStack = 10 * 1024;  // TLS handshakes need about 8 KB

struct ClientDeleter {
  void operator()(esp_http_client* c) const {
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
  }
};
using Client = std::unique_ptr<esp_http_client, ClientDeleter>;

bool is_redirect(int status) {
  return status == 301 || status == 302 || status == 303 || status == 307 || status == 308;
}

void task_main(void* arg) {
  std::unique_ptr<std::function<void()>> work(static_cast<std::function<void()>*>(arg));
  (*work)();
  work.reset();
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
  for (int hop = 0;; ++hop) {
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
    if (post || !is_redirect(res.status)) break;
    if (hop >= kMaxRedirects || esp_http_client_set_redirection(c.get()) != ESP_OK) {
      res.error = "Too many redirects";
      return res;
    }
    esp_http_client_close(c.get());
  }
  std::string chunk(kChunk, '\0');
  for (;;) {
    const int n = esp_http_client_read(c.get(), chunk.data(), static_cast<int>(chunk.size()));
    if (n < 0) {
      res.error = "Connection dropped";
      return res;
    }
    if (n == 0) break;
    if (res.body.size() + static_cast<std::size_t>(n) > req.max_bytes) {
      res.error = "Too large";
      return res;
    }
    res.body.append(chunk.data(), static_cast<std::size_t>(n));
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
