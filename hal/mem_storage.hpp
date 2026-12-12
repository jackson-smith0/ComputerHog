#pragma once

#include <map>

#include "hal/storage.hpp"

namespace hog {

// Storage held in memory, for tests. Tracks how much of each file has been synced so a
// test can simulate a power cut.
class MemStorage : public Storage {
 public:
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

  std::size_t synced_size(std::string_view path) const;
  // Every file loses the bytes written since its last sync.
  void power_cut();

 private:
  struct File {
    std::vector<std::uint8_t> data;
    std::size_t synced = 0;
  };
  std::map<std::string, File, std::less<>> files_;
};

}  // namespace hog
