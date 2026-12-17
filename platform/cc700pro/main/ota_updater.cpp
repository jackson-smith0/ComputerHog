// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/cc700pro/main/ota_updater.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "core/update/boot_guard.hpp"
#include "core/update/version.hpp"
#include "esp_app_desc.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "mbedtls/base64.h"
#include "mbedtls/pk.h"
#include "mbedtls/sha256.h"
#include "platform/cc700pro/main/https_fetch.hpp"
#include "platform/cc700pro/main/power.hpp"

#if HOG_UPDATE_KEY
extern const char update_key_pem_start[] asm("_binary_update_key_pub_pem_start");
#endif

namespace hog::cc700 {
namespace {

const char* const TAG = "ota";
constexpr const char* kProjectName = "computerhog";
// TLS, flash writes and the signature check need room; flash writes need internal RAM.
constexpr std::uint32_t kJobStack = 10240;
constexpr std::size_t kMaxSignature = 512;

// Kept across a reset (not a power cut): the trial start count, and the version that was given
// up on, to say so after the rollback.
RTC_NOINIT_ATTR std::uint32_t g_guard_magic;
RTC_NOINIT_ATTR std::uint32_t g_guard_starts;
RTC_NOINIT_ATTR std::uint32_t g_rolled_back_magic;
RTC_NOINIT_ATTR char g_rolled_back_from[32];

bool running_on_trial() {
  esp_ota_img_states_t state;
  const esp_partition_t* running = esp_ota_get_running_partition();
  if (running == nullptr || esp_ota_get_state_partition(running, &state) != ESP_OK) return false;
  return state == ESP_OTA_IMG_NEW || state == ESP_OTA_IMG_PENDING_VERIFY;
}

bool signature_ok(const std::uint8_t hash[32], const std::vector<std::uint8_t>& sig) {
#if HOG_UPDATE_KEY
  mbedtls_pk_context pk;
  mbedtls_pk_init(&pk);
  int rc = mbedtls_pk_parse_public_key(&pk, reinterpret_cast<const unsigned char*>(update_key_pem_start),
                                       std::strlen(update_key_pem_start) + 1);
  if (rc == 0) rc = mbedtls_pk_verify(&pk, MBEDTLS_MD_SHA256, hash, 32, sig.data(), sig.size());
  mbedtls_pk_free(&pk);
  if (rc != 0) ESP_LOGW(TAG, "signature check: -0x%04x", static_cast<unsigned>(-rc));
  return rc == 0;
#else
  (void)hash;
  (void)sig;
  return false;
#endif
}

// Writes an image into the slot not running, hashing it on the way.
class OtaSink : public DownloadSink {
 public:
  ~OtaSink() override { abort(); }

  std::string begin(std::uint32_t size) {
    part_ = esp_ota_get_next_update_partition(nullptr);
    if (part_ == nullptr) return "No spare slot";
    if (size == 0 || size > part_->size) return "Wrong size for this unit";
    size_ = size;
    return start() ? "" : "Could not prepare the slot";
  }

  std::uint64_t have() const override { return written_; }

  bool write(const std::uint8_t* data, std::size_t len) override {
    if (!active_ || written_ + len > size_) return false;
    if (esp_ota_write(handle_, data, len) != ESP_OK) return false;
    mbedtls_sha256_update(&sha_, data, len);
    written_ += len;
    return true;
  }

  bool restart() override {
    abort();
    return start();
  }

  // Checks everything and sets the image to start next time. Empty on success. `release_tag`
  // is the GitHub release it came from, empty for a push (see image_version_problem).
  std::string finish(const std::vector<std::uint8_t>& sig, const std::string& release_tag, std::string& version) {
    if (!active_) return "Nothing received";
    if (written_ != size_) return "Incomplete";
    std::uint8_t hash[32];
    mbedtls_sha256_finish(&sha_, hash);
    if (!signature_ok(hash, sig)) {
#if HOG_UPDATE_KEY
      return "Not signed with your key";
#else
      return "This build has no update key";
#endif
    }
    active_ = false;
    if (esp_ota_end(handle_) != ESP_OK) return "Not a valid image";
    esp_app_desc_t desc;
    if (esp_ota_get_partition_description(part_, &desc) != ESP_OK ||
        std::strncmp(desc.project_name, kProjectName, sizeof desc.project_name) != 0) {
      return "Not ComputerHog firmware";
    }
    const std::string old = image_version_problem(desc.version, esp_app_get_description()->version, release_tag);
    if (!old.empty()) {
      ESP_LOGW(TAG, "refused %s: %s", desc.version, old.c_str());
      return old;
    }
    if (esp_ota_set_boot_partition(part_) != ESP_OK) return "Could not set it to start";
    version = desc.version;
    ESP_LOGI(TAG, "%s installed in %s, starts next time", desc.version, part_->label);
    return "";
  }

 private:
  bool start() {
    written_ = 0;
    mbedtls_sha256_init(&sha_);
    mbedtls_sha256_starts(&sha_, 0);
    active_ = esp_ota_begin(part_, size_, &handle_) == ESP_OK;
    return active_;
  }
  void abort() {
    if (active_) esp_ota_abort(handle_);
    if (active_) mbedtls_sha256_free(&sha_);
    active_ = false;
  }

  const esp_partition_t* part_ = nullptr;
  esp_ota_handle_t handle_ = 0;
  mbedtls_sha256_context sha_;
  std::uint32_t size_ = 0;
  std::uint64_t written_ = 0;
  bool active_ = false;
};

std::string wifi_ip() {
  esp_netif_t* sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
  esp_netif_ip_info_t info;
  if (sta == nullptr || esp_netif_get_ip_info(sta, &info) != ESP_OK || info.ip.addr == 0) return "";
  char ip[16];
  std::snprintf(ip, sizeof ip, IPSTR, IP2STR(&info.ip));
  return ip;
}

}  // namespace

void ota_boot_guard() {
  BootGuardMemory mem{g_guard_magic, g_guard_starts};
  const bool trial = running_on_trial();
  const BootDecision d = boot_guard_on_start(mem, trial, esp_reset_reason() == ESP_RST_POWERON);
  g_guard_magic = mem.magic;
  g_guard_starts = mem.starts;
  const esp_partition_t* running = esp_ota_get_running_partition();
  if (d == BootDecision::kTrial) {
    ESP_LOGW(TAG, "new firmware in %s, start %u of %u before it confirms itself", running->label,
             static_cast<unsigned>(mem.starts), static_cast<unsigned>(kMaxTrialStarts));
  }
  if (d != BootDecision::kRollBack) return;
  const esp_partition_t* previous = esp_ota_get_next_update_partition(nullptr);
  ESP_LOGE(TAG, "the new firmware in %s keeps resetting: going back to %s", running->label,
           previous != nullptr ? previous->label : "(none)");
  if (previous == nullptr || esp_ota_set_boot_partition(previous) != ESP_OK) {
    ESP_LOGE(TAG, "the previous firmware is not there to go back to; staying");
    return;
  }
  std::snprintf(g_rolled_back_from, sizeof g_rolled_back_from, "%s", esp_app_get_description()->version);
  g_rolled_back_magic = kBootGuardMagic;
  esp_restart();
}

void ota_confirm() {
  if (!running_on_trial()) return;
  const esp_err_t err = esp_ota_mark_app_valid_cancel_rollback();
  ESP_LOGI(TAG, "new firmware confirmed: %s", esp_err_to_name(err));
}

OtaUpdater::OtaUpdater() {
  if (g_rolled_back_magic == kBootGuardMagic) {
    g_rolled_back_magic = 0;
    g_rolled_back_from[sizeof g_rolled_back_from - 1] = '\0';
    status_.message = std::string(g_rolled_back_from) + " didn't start, so this one is back";
    return;
  }
  // A bootloader with rollback support may have gone back by itself: the start after the crash
  // then runs the previous slot, and the slot given up on is marked invalid or aborted.
  const esp_reset_reason_t why = esp_reset_reason();
  const bool after_crash = why == ESP_RST_PANIC || why == ESP_RST_INT_WDT || why == ESP_RST_TASK_WDT ||
                           why == ESP_RST_WDT || why == ESP_RST_BROWNOUT;
  const esp_partition_t* given_up = esp_ota_get_last_invalid_partition();
  esp_app_desc_t desc;
  if (after_crash && given_up != nullptr && esp_ota_get_partition_description(given_up, &desc) == ESP_OK) {
    ESP_LOGW(TAG, "the bootloader went back from %s (%s)", desc.version, given_up->label);
    status_.message = std::string(desc.version) + " didn't start, so this one is back";
  }
}

OtaUpdater::~OtaUpdater() { stop_listening(); }

std::string OtaUpdater::running_version() const { return esp_app_get_description()->version; }

UpdateStatus OtaUpdater::status() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return status_;
}

void OtaUpdater::set(UpdateStage stage, std::string version, std::string message) {
  std::lock_guard<std::mutex> lock(mutex_);
  status_.stage = stage;
  status_.version = std::move(version);
  status_.message = std::move(message);
  status_.percent = 0;
}

void OtaUpdater::set_percent(int pct) {
  std::lock_guard<std::mutex> lock(mutex_);
  status_.percent = pct;
}

bool OtaUpdater::start_job(UpdateStage stage, void (*task)(void*)) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (update_busy(status_.stage)) return false;
    status_.stage = stage;
    status_.percent = 0;
    status_.message.clear();
  }
  cancel_ = false;
  if (xTaskCreate(task, "ota_job", kJobStack, this, 5, nullptr) != pdPASS) {
    set(UpdateStage::kFailed, "", "Out of memory");
    return false;
  }
  return true;
}

void OtaUpdater::check() { start_job(UpdateStage::kChecking, check_task); }

void OtaUpdater::install() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (status_.stage != UpdateStage::kAvailable) return;
  }
  const std::string version = release_.tag;
  if (start_job(UpdateStage::kDownloading, install_task)) {
    std::lock_guard<std::mutex> lock(mutex_);
    status_.version = version;
  }
}

void OtaUpdater::check_task(void* self) {
  {
    const BoostScope fast(Boost::kUpdate);  // TLS handshakes and signature checks
    static_cast<OtaUpdater*>(self)->run_check();
  }
  vTaskDelete(nullptr);
}

void OtaUpdater::install_task(void* self) {
  {
    const BoostScope fast(Boost::kUpdate);
    static_cast<OtaUpdater*>(self)->run_install();
  }
  vTaskDelete(nullptr);
}

void OtaUpdater::run_check() {
  std::string body;
  const FetchResult r = https_get_text(kLatestReleaseUrl, 256 * 1024, body);
  if (r.status == 404) {
    set(UpdateStage::kFailed, "", "No releases yet");
    return;
  }
  if (!r.ok) {
    set(UpdateStage::kFailed, "", r.error);
    return;
  }
  const ReleaseParse p = parse_latest_release(body);
  if (!p.release) {
    set(UpdateStage::kFailed, "", p.error);
    return;
  }
  ESP_LOGI(TAG, "latest release %s, running %s", p.release->tag.c_str(), running_version().c_str());
  if (!is_newer_release(p.release->tag, running_version())) {
    set(UpdateStage::kUpToDate, p.release->tag);
    return;
  }
  {
    std::lock_guard<std::mutex> lock(mutex_);
    release_ = *p.release;
  }
  set(UpdateStage::kAvailable, p.release->tag);
}

void OtaUpdater::run_install() {
  ReleaseInfo rel;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    rel = release_;
  }
  std::string sig_text;
  FetchResult r = https_get_text(rel.signature_url, kMaxSignature, sig_text);
  if (!r.ok) {
    set(UpdateStage::kFailed, "", "No signature: " + r.error);
    return;
  }
  OtaSink sink;
  const std::string problem = sink.begin(rel.firmware_size);
  if (!problem.empty()) {
    set(UpdateStage::kFailed, "", problem);
    return;
  }
  FetchOptions o;
  o.cancel = &cancel_;
  o.progress = [&](std::uint64_t have, std::uint64_t) {
    set_percent(static_cast<int>(have * 100 / rel.firmware_size));
  };
  r = https_fetch(rel.firmware_url, sink, o);
  if (!r.ok) {
    set(UpdateStage::kFailed, "", cancel_ ? "Download stopped for the ride" : "Download: " + r.error);
    return;
  }
  std::string version;
  const std::string bad =
      sink.finish(std::vector<std::uint8_t>(sig_text.begin(), sig_text.end()), rel.tag, version);
  if (!bad.empty()) {
    set(UpdateStage::kFailed, "", bad);
    return;
  }
  set(UpdateStage::kInstalled, version);
}

void OtaUpdater::cancel() { cancel_ = true; }

void OtaUpdater::restart() {
  ESP_LOGI(TAG, "restarting into the new firmware");
  esp_restart();
}

// Pushes from the computer ---------------------------------------------------------------------

void OtaUpdater::listen(bool on) {
  if (!on) {
    // Leaving kListening under the lock makes a push that arrives from here on get 409 at once
    // (receive() checks the stage first), so httpd_stop() never waits for a whole transfer.
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (status_.stage == UpdateStage::kReceiving) return;  // the handler is running
      if (status_.stage == UpdateStage::kListening) status_.stage = UpdateStage::kIdle;
      status_.address.clear();
    }
    stop_listening();
    return;
  }
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (update_busy(status_.stage)) return;
  }
  const std::string ip = wifi_ip();
  if (ip.empty()) {
    set(UpdateStage::kFailed, "", "Join Wi-Fi first");
    return;
  }
  if (server_ == nullptr) {
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.server_port = kPushPort;
    cfg.ctrl_port = kPushPort + 100;
    cfg.stack_size = kJobStack;
    cfg.recv_wait_timeout = 20;
    cfg.max_open_sockets = 2;
    if (httpd_start(&server_, &cfg) != ESP_OK) {
      server_ = nullptr;
      set(UpdateStage::kFailed, "", "Could not listen");
      return;
    }
    const httpd_uri_t update{"/update", HTTP_POST, on_update, this};
    const httpd_uri_t info{"/info", HTTP_GET, on_info, this};
    httpd_register_uri_handler(server_, &update);
    httpd_register_uri_handler(server_, &info);
  }
  discovery_run_ = true;
  if (!discovery_alive_.load()) {
    discovery_alive_ = true;
    if (xTaskCreate(discovery_task, "ota_find", 4096, this, 4, nullptr) != pdPASS) discovery_alive_ = false;
  }
  {
    std::lock_guard<std::mutex> lock(mutex_);
    status_.stage = UpdateStage::kListening;
    status_.address = ip;
    status_.message.clear();
    status_.percent = 0;
  }
  ESP_LOGI(TAG, "waiting for an image on %s:%d", ip.c_str(), kPushPort);
}

void OtaUpdater::stop_listening() {
  discovery_run_ = false;
  if (server_ != nullptr) {
    httpd_stop(server_);
    server_ = nullptr;
  }
}

esp_err_t OtaUpdater::on_info(httpd_req_t* req) {
  auto* self = static_cast<OtaUpdater*>(req->user_ctx);
  const std::string body = "{\"name\":\"computerhog\",\"version\":\"" + self->running_version() + "\"}";
  httpd_resp_set_type(req, "application/json");
  return httpd_resp_send(req, body.c_str(), static_cast<ssize_t>(body.size()));
}

esp_err_t OtaUpdater::on_update(httpd_req_t* req) {
  const BoostScope fast(Boost::kUpdate);
  return static_cast<OtaUpdater*>(req->user_ctx)->receive(req);
}

esp_err_t OtaUpdater::receive(httpd_req_t* req) {
  char sig_b64[kMaxSignature];
  if (httpd_req_get_hdr_value_str(req, "X-Signature", sig_b64, sizeof sig_b64) != ESP_OK) {
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "No X-Signature header: use tools/ota/push.py");
  }
  std::vector<std::uint8_t> sig(kMaxSignature);
  std::size_t sig_len = 0;
  if (mbedtls_base64_decode(sig.data(), sig.size(), &sig_len, reinterpret_cast<const unsigned char*>(sig_b64),
                            std::strlen(sig_b64)) != 0) {
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "X-Signature is not base64");
  }
  sig.resize(sig_len);
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (status_.stage != UpdateStage::kListening) {
      httpd_resp_set_status(req, "409 Conflict");
      return httpd_resp_sendstr(req, "Open Settings > Updates > Send from computer on the unit first\n");
    }
    status_.stage = UpdateStage::kReceiving;
    status_.percent = 0;
  }
  const auto size = static_cast<std::uint32_t>(req->content_len);
  ESP_LOGI(TAG, "receiving %u bytes from the computer", static_cast<unsigned>(size));
  auto fail = [&](const std::string& why) {
    set(UpdateStage::kFailed, "", "From computer: " + why);
    httpd_resp_set_status(req, "422 Unprocessable Content");
    return httpd_resp_sendstr(req, (why + "\n").c_str());
  };
  OtaSink sink;
  std::string problem = sink.begin(size);
  if (!problem.empty()) return fail(problem);
  std::vector<std::uint8_t> buf(4096);
  std::uint32_t left = size;
  int timeouts = 0;
  while (left > 0) {
    const int n = httpd_req_recv(req, reinterpret_cast<char*>(buf.data()), std::min<std::uint32_t>(left, buf.size()));
    if (n == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 3) continue;
    if (n <= 0) {
      set(UpdateStage::kFailed, "", "From computer: transfer stopped");
      return ESP_FAIL;  // closes the connection
    }
    timeouts = 0;
    if (!sink.write(buf.data(), static_cast<std::size_t>(n))) return fail("Could not write the slot");
    left -= static_cast<std::uint32_t>(n);
    set_percent(static_cast<int>(static_cast<std::uint64_t>(size - left) * 100 / size));
  }
  std::string version;
  problem = sink.finish(sig, "", version);
  if (!problem.empty()) return fail(problem);
  set(UpdateStage::kInstalled, version);
  const std::string reply = "Installed " + version + ". Restart it from Settings > Updates on the unit.\n";
  return httpd_resp_sendstr(req, reply.c_str());
}

void OtaUpdater::discovery_task(void* p) {
  auto* self = static_cast<OtaUpdater*>(p);
  const int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(kDiscoveryPort);
  addr.sin_addr.s_addr = htonl(INADDR_ANY);
  timeval tv{0, 500000};
  if (sock >= 0) setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
  if (sock < 0 || bind(sock, reinterpret_cast<sockaddr*>(&addr), sizeof addr) != 0) {
    ESP_LOGW(TAG, "discovery port not open");
  } else {
    const std::string reply = "computerhog " + self->running_version();
    char buf[64];
    while (self->discovery_run_.load()) {
      sockaddr_in from{};
      socklen_t from_len = sizeof from;
      const int n = recvfrom(sock, buf, sizeof buf - 1, 0, reinterpret_cast<sockaddr*>(&from), &from_len);
      if (n <= 0) continue;
      buf[n] = '\0';
      if (std::strncmp(buf, "computerhog?", 12) != 0) continue;
      sendto(sock, reply.data(), reply.size(), 0, reinterpret_cast<sockaddr*>(&from), from_len);
    }
  }
  if (sock >= 0) close(sock);
  self->discovery_alive_ = false;
  vTaskDelete(nullptr);
}

}  // namespace hog::cc700
