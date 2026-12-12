#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace hog {

// The few file operations ride recording and settings need. Paths are relative and use '/'.
// Parent folders are created as needed. Every call reports failure instead of aborting.
class Storage {
 public:
  virtual ~Storage() = default;
  // Appends to the file, creating it if missing.
  virtual bool append(std::string_view path, std::span<const std::uint8_t> data) = 0;
  // Overwrites bytes inside an existing file.
  virtual bool write_at(std::string_view path, std::size_t offset,
                        std::span<const std::uint8_t> data) = 0;
  // Makes everything written so far survive a power cut.
  virtual bool sync(std::string_view path) = 0;
  virtual bool truncate(std::string_view path, std::size_t size) = 0;
  virtual std::optional<std::vector<std::uint8_t>> read(std::string_view path) = 0;
  // At most `len` bytes starting at `offset`: empty at or past the end, nothing if missing.
  virtual std::optional<std::vector<std::uint8_t>> read_at(std::string_view path,
                                                           std::size_t offset,
                                                           std::size_t len) = 0;
  virtual std::optional<std::size_t> size(std::string_view path) = 0;
  // Replaces the whole file so that a power cut leaves either the old or the new contents.
  virtual bool write_atomic(std::string_view path, std::span<const std::uint8_t> data) = 0;
  virtual bool rename(std::string_view from, std::string_view to) = 0;
  virtual bool remove(std::string_view path) = 0;
  virtual bool exists(std::string_view path) = 0;
  // Names of the files directly in `dir`, sorted. Empty if the folder is missing.
  virtual std::vector<std::string> list(std::string_view dir) = 0;
};

}  // namespace hog
