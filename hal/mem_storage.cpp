#include "hal/mem_storage.hpp"

#include <algorithm>

namespace hog {

bool MemStorage::append(std::string_view path, std::span<const std::uint8_t> data) {
  auto& f = files_[std::string(path)];
  f.data.insert(f.data.end(), data.begin(), data.end());
  return true;
}

bool MemStorage::write_at(std::string_view path, std::size_t offset,
                          std::span<const std::uint8_t> data) {
  auto it = files_.find(path);
  if (it == files_.end() || offset + data.size() > it->second.data.size()) return false;
  std::copy(data.begin(), data.end(), it->second.data.begin() + static_cast<std::ptrdiff_t>(offset));
  // An in-place patch only counts as durable after the next sync.
  it->second.synced = std::min(it->second.synced, offset);
  return true;
}

bool MemStorage::sync(std::string_view path) {
  auto it = files_.find(path);
  if (it == files_.end()) return false;
  it->second.synced = it->second.data.size();
  return true;
}

bool MemStorage::truncate(std::string_view path, std::size_t size) {
  auto it = files_.find(path);
  if (it == files_.end() || size > it->second.data.size()) return false;
  it->second.data.resize(size);
  it->second.synced = std::min(it->second.synced, size);
  return true;
}

std::optional<std::vector<std::uint8_t>> MemStorage::read(std::string_view path) {
  auto it = files_.find(path);
  if (it == files_.end()) return std::nullopt;
  return it->second.data;
}

std::optional<std::vector<std::uint8_t>> MemStorage::read_at(std::string_view path,
                                                             std::size_t offset,
                                                             std::size_t len) {
  auto it = files_.find(path);
  if (it == files_.end()) return std::nullopt;
  const auto& d = it->second.data;
  if (offset >= d.size()) return std::vector<std::uint8_t>{};
  const std::size_t n = std::min(len, d.size() - offset);
  return std::vector<std::uint8_t>(d.begin() + static_cast<std::ptrdiff_t>(offset),
                                   d.begin() + static_cast<std::ptrdiff_t>(offset + n));
}

std::optional<std::size_t> MemStorage::size(std::string_view path) {
  auto it = files_.find(path);
  if (it == files_.end()) return std::nullopt;
  return it->second.data.size();
}

bool MemStorage::write_atomic(std::string_view path, std::span<const std::uint8_t> data) {
  File f;
  f.data.assign(data.begin(), data.end());
  f.synced = f.data.size();
  files_[std::string(path)] = std::move(f);
  return true;
}

bool MemStorage::rename(std::string_view from, std::string_view to) {
  auto it = files_.find(from);
  if (it == files_.end()) return false;
  File f = std::move(it->second);
  files_.erase(it);
  files_[std::string(to)] = std::move(f);
  return true;
}

bool MemStorage::remove(std::string_view path) {
  auto it = files_.find(path);
  if (it == files_.end()) return false;
  files_.erase(it);
  return true;
}

bool MemStorage::exists(std::string_view path) { return files_.find(path) != files_.end(); }

std::vector<std::string> MemStorage::list(std::string_view dir) {
  std::vector<std::string> out;
  const std::string prefix = std::string(dir) + "/";
  for (const auto& [name, f] : files_) {
    if (name.size() > prefix.size() && name.compare(0, prefix.size(), prefix) == 0 &&
        name.find('/', prefix.size()) == std::string::npos) {
      out.push_back(name.substr(prefix.size()));
    }
  }
  return out;  // std::map keeps them sorted
}

std::size_t MemStorage::synced_size(std::string_view path) const {
  auto it = files_.find(path);
  return it == files_.end() ? 0 : it->second.synced;
}

void MemStorage::power_cut() {
  for (auto& [name, f] : files_) f.data.resize(f.synced);
}

}  // namespace hog
