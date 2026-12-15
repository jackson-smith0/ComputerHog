// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/cc700pro/main/https_fetch.hpp"

#include <cstdio>
#include <memory>
#include <vector>

#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mbedtls/sha256.h"

namespace hog::cc700 {
namespace {

const char* const TAG = "fetch";
constexpr int kMaxRedirects = 5;
constexpr std::size_t kChunk = 4096;

struct ClientDeleter {
  void operator()(esp_http_client* c) const {
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
  }
};
using Client = std::unique_ptr<esp_http_client, ClientDeleter>;

Client make_client(const std::string& url) {
  esp_http_client_config_t cfg{};
  cfg.url = url.c_str();
  cfg.crt_bundle_attach = esp_crt_bundle_attach;
  cfg.timeout_ms = 15000;
  cfg.buffer_size = 4096;  // GitHub's redirect Location headers run to ~1 KB
  cfg.buffer_size_tx = 2048;
  cfg.user_agent = "ComputerHog";
  cfg.disable_auto_redirect = true;
  return Client(esp_http_client_init(&cfg));
}

bool is_redirect(int status) {
  return status == 301 || status == 302 || status == 303 || status == 307 || status == 308;
}

// Opens `url` (asking for bytes from `from` on) and follows redirects. Returns the client with
// its headers read, or null with `r` saying why.
Client open_following(const std::string& url, std::uint64_t from, FetchResult& r, std::int64_t& length) {
  Client c = make_client(url);
  if (!c) {
    r.error = "Out of memory";
    return nullptr;
  }
  for (int hop = 0; hop <= kMaxRedirects; ++hop) {
    if (from > 0) {
      char range[40];
      std::snprintf(range, sizeof range, "bytes=%llu-", static_cast<unsigned long long>(from));
      esp_http_client_set_header(c.get(), "Range", range);
    }
    const esp_err_t err = esp_http_client_open(c.get(), 0);
    if (err != ESP_OK) {
      r.error = "No connection";
      ESP_LOGW(TAG, "open: %s", esp_err_to_name(err));
      return nullptr;
    }
    length = esp_http_client_fetch_headers(c.get());
    r.status = esp_http_client_get_status_code(c.get());
    if (!is_redirect(r.status)) return c;
    if (esp_http_client_set_redirection(c.get()) != ESP_OK) break;
    esp_http_client_close(c.get());
  }
  r.error = "Too many redirects";
  return nullptr;
}

}  // namespace

FetchResult https_fetch(const std::string& url, DownloadSink& sink, const FetchOptions& options) {
  FetchResult r;
  std::vector<std::uint8_t> buf(kChunk);
  std::uint64_t total = 0;
  for (int attempt = 0; attempt < options.attempts; ++attempt) {
    if (attempt > 0) vTaskDelay(pdMS_TO_TICKS(1000 * attempt));
    if (options.cancel != nullptr && options.cancel->load()) {
      r.error = "Cancelled";
      return r;
    }
    const std::uint64_t from = sink.have();
    std::int64_t length = 0;
    Client c = open_following(url, from, r, length);
    if (!c) continue;
    if (r.status == 416 && total != 0 && from == total) {
      r.ok = true;  // already complete
      return r;
    }
    if (r.status == 200 && from > 0) {
      if (!sink.restart()) {
        r.error = "Could not start again";
        return r;
      }
    } else if (r.status != 200 && r.status != 206) {
      r.error = "Server answered " + std::to_string(r.status);
      if (r.status >= 400 && r.status < 500) return r;  // asking again will not help
      continue;
    }
    if (length > 0) total = sink.have() + static_cast<std::uint64_t>(length);
    for (;;) {
      if (options.cancel != nullptr && options.cancel->load()) {
        r.error = "Cancelled";
        return r;
      }
      const int n = esp_http_client_read(c.get(), reinterpret_cast<char*>(buf.data()), static_cast<int>(buf.size()));
      if (n < 0) break;  // dropped: resume
      if (n == 0) {
        if (esp_http_client_is_complete_data_received(c.get())) {
          r.ok = true;
          return r;
        }
        break;
      }
      if (!sink.write(buf.data(), static_cast<std::size_t>(n))) {
        r.error = "Could not save";
        return r;
      }
      if (options.progress) options.progress(sink.have(), total);
    }
    r.error = "Connection dropped";
    ESP_LOGW(TAG, "dropped at %llu bytes, try %d", static_cast<unsigned long long>(sink.have()), attempt + 1);
  }
  return r;
}

namespace {

class StringSink : public DownloadSink {
 public:
  StringSink(std::string& out, std::size_t max) : out_(out), max_(max) { out_.clear(); }
  std::uint64_t have() const override { return out_.size(); }
  bool write(const std::uint8_t* d, std::size_t n) override {
    if (out_.size() + n > max_) return false;
    out_.append(reinterpret_cast<const char*>(d), n);
    return true;
  }
  bool restart() override {
    out_.clear();
    return true;
  }

 private:
  std::string& out_;
  std::size_t max_;
};

}  // namespace

FetchResult https_get_text(const std::string& url, std::size_t max_bytes, std::string& out) {
  StringSink sink(out, max_bytes);
  FetchOptions o;
  o.attempts = 2;
  return https_fetch(url, sink, o);
}

// FileSink -----------------------------------------------------------------------------------

FileSink::FileSink(std::string path, std::uint64_t expected_size, std::string expected_sha256)
    : path_(std::move(path)),
      part_(path_ + ".part"),
      expected_size_(expected_size),
      expected_sha256_(std::move(expected_sha256)) {
  auto* sha = new mbedtls_sha256_context;
  mbedtls_sha256_init(sha);
  sha_ = sha;
  open_part(true);
}

FileSink::~FileSink() {
  if (file_ != nullptr) std::fclose(static_cast<FILE*>(file_));
  auto* sha = static_cast<mbedtls_sha256_context*>(sha_);
  mbedtls_sha256_free(sha);
  delete sha;
}

bool FileSink::open_part(bool append) {
  if (file_ != nullptr) std::fclose(static_cast<FILE*>(file_));
  file_ = nullptr;
  have_ = 0;
  auto* sha = static_cast<mbedtls_sha256_context*>(sha_);
  mbedtls_sha256_starts(sha, 0);
  // Resuming: hash what is already there so the check at the end covers the whole file.
  if (append) {
    if (FILE* old = std::fopen(part_.c_str(), "rb")) {
      std::vector<std::uint8_t> buf(kChunk);
      std::size_t n = 0;
      while ((n = std::fread(buf.data(), 1, buf.size(), old)) > 0) {
        mbedtls_sha256_update(sha, buf.data(), n);
        have_ += n;
      }
      std::fclose(old);
    }
  }
  file_ = std::fopen(part_.c_str(), append ? "ab" : "wb");
  return file_ != nullptr;
}

bool FileSink::write(const std::uint8_t* data, std::size_t len) {
  if (file_ == nullptr) return false;
  if (std::fwrite(data, 1, len, static_cast<FILE*>(file_)) != len) return false;
  mbedtls_sha256_update(static_cast<mbedtls_sha256_context*>(sha_), data, len);
  have_ += len;
  return true;
}

bool FileSink::restart() { return open_part(false); }

std::string FileSink::finish() {
  if (file_ == nullptr) return "Could not save";
  const bool flushed = std::fclose(static_cast<FILE*>(file_)) == 0;
  file_ = nullptr;
  std::uint8_t hash[32];
  mbedtls_sha256_finish(static_cast<mbedtls_sha256_context*>(sha_), hash);
  std::string problem;
  if (!flushed) problem = "Could not save";
  if (problem.empty() && expected_size_ != 0 && have_ != expected_size_) problem = "Wrong size";
  if (problem.empty() && !expected_sha256_.empty()) {
    char hex[65];
    for (int i = 0; i < 32; ++i) std::snprintf(hex + 2 * i, 3, "%02x", hash[i]);
    if (expected_sha256_ != hex) problem = "Checksum does not match";
  }
  if (!problem.empty()) {
    std::remove(part_.c_str());
    return problem;
  }
  std::remove(path_.c_str());
  if (std::rename(part_.c_str(), path_.c_str()) != 0) return "Could not save";
  return "";
}

void FileSink::discard() {
  if (file_ != nullptr) std::fclose(static_cast<FILE*>(file_));
  file_ = nullptr;
  std::remove(part_.c_str());
}

}  // namespace hog::cc700
