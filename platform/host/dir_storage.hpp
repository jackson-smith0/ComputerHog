#pragma once

#include <filesystem>

#include "hal/storage.hpp"

namespace hog {

// Storage in a folder on the computer, used by the simulator.
class DirStorage : public Storage {
 public:
  explicit DirStorage(std::filesystem::path root);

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
  std::filesystem::path full(std::string_view path, bool make_parent) const;
  std::filesystem::path root_;
};

}  // namespace hog
