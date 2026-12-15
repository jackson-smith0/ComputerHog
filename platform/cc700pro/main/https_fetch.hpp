// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

namespace hog::cc700 {

// Where a download goes. The download can be resumed: it asks the server for the bytes after
// have() (an HTTP Range request) after a dropped connection.
class DownloadSink {
 public:
  virtual ~DownloadSink() = default;
  // Bytes held so far, from this download or an earlier one.
  virtual std::uint64_t have() const = 0;
  virtual bool write(const std::uint8_t* data, std::size_t len) = 0;
  // The server sent the whole file again (it ignored the Range): drop what is held.
  virtual bool restart() = 0;
};

struct FetchResult {
  bool ok = false;
  int status = 0;     // the last HTTP status
  std::string error;  // for the screen when not ok
};

struct FetchOptions {
  int attempts = 4;  // tries in all, resuming after each dropped connection
  // Called as bytes arrive, with the bytes held and the full size (0 when not known).
  std::function<void(std::uint64_t, std::uint64_t)> progress;
  const std::atomic<bool>* cancel = nullptr;
};

// HTTPS GET into `sink`, following redirects (GitHub release files redirect to their CDN),
// checked against the certificate bundle in the firmware. Streams: nothing is held in memory.
FetchResult https_fetch(const std::string& url, DownloadSink& sink, const FetchOptions& options = {});

// HTTPS GET of a small answer (an API reply) into `out`, at most `max_bytes`. An HTTP error
// such as 404 is not followed by its body: check `status`.
FetchResult https_get_text(const std::string& url, std::size_t max_bytes, std::string& out);

// A file on the eMMC that is written as `<path>.part` and renamed to `path` only once complete,
// so a half-done download is never opened. A `.part` left from an earlier try is resumed. With
// `expected_size` or `expected_sha256` (64 hex digits) set, finish() checks them.
class FileSink : public DownloadSink {
 public:
  FileSink(std::string path, std::uint64_t expected_size = 0, std::string expected_sha256 = "");
  ~FileSink() override;
  FileSink(const FileSink&) = delete;
  FileSink& operator=(const FileSink&) = delete;

  std::uint64_t have() const override { return have_; }
  bool write(const std::uint8_t* data, std::size_t len) override;
  bool restart() override;
  // Checks and renames; on a mismatch the .part file is deleted. Empty on success.
  std::string finish();
  // Deletes the .part file.
  void discard();

 private:
  bool open_part(bool append);

  std::string path_, part_;
  std::uint64_t expected_size_;
  std::string expected_sha256_;
  std::uint64_t have_ = 0;
  void* file_ = nullptr;  // FILE*
  void* sha_ = nullptr;   // mbedtls_sha256_context*
};

}  // namespace hog::cc700
