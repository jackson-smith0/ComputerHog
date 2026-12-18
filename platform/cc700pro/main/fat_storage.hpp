#pragma once

#include <mutex>
#include <string>

#include "hal/storage.hpp"

namespace hog {

// Storage in a folder of the eMMC's FAT volume, with plain POSIX calls (no std::filesystem).
// FAT cannot rename over an existing file, so write_atomic swaps through "<name>.old": a power
// cut in the middle leaves the new file as "<name>.tmp" next to "<name>.old", and the next access
// finishes the swap. list() leaves those two suffixes out, and remove() deletes them with the
// file. Every call holds one lock, so the UI and a background task (the Ride with GPS sync) can
// share it: a reader never meets a write_atomic half way. Also builds on the host, where tests run it.
class FatStorage : public Storage {
 public:
  explicit FatStorage(std::string root);

  bool append(std::string_view path, std::span<const std::uint8_t> data) override;
  bool write_at(std::string_view path, std::size_t offset, std::span<const std::uint8_t> data) override;
  bool sync(std::string_view path) override;
  bool truncate(std::string_view path, std::size_t size) override;
  std::optional<std::vector<std::uint8_t>> read(std::string_view path) override;
  std::optional<std::vector<std::uint8_t>> read_at(std::string_view path, std::size_t offset,
                                                   std::size_t len) override;
  std::optional<std::size_t> size(std::string_view path) override;
  bool write_atomic(std::string_view path, std::span<const std::uint8_t> data) override;
  bool rename(std::string_view from, std::string_view to) override;
  bool remove(std::string_view path) override;
  bool exists(std::string_view path) override;
  std::vector<std::string> list(std::string_view dir) override;

 private:
  // The full path, after finishing an interrupted write_atomic of it.
  std::string full(std::string_view path, bool make_parent);
  std::string root_;
  std::recursive_mutex mu_;
};

}  // namespace hog
