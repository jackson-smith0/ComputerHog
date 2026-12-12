#include "platform/host/dir_storage.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>

namespace hog {
namespace fs = std::filesystem;

namespace {

bool write_all(std::FILE* f, std::span<const std::uint8_t> data) {
  return data.empty() || std::fwrite(data.data(), 1, data.size(), f) == data.size();
}

bool fsync_path(const fs::path& p) {
  const int fd = ::open(p.c_str(), O_RDONLY);
  if (fd < 0) return false;
  const bool ok = ::fsync(fd) == 0;
  ::close(fd);
  return ok;
}

}  // namespace

DirStorage::DirStorage(fs::path root) : root_(std::move(root)) {
  std::error_code ec;
  fs::create_directories(root_, ec);
}

fs::path DirStorage::full(std::string_view path, bool make_parent) const {
  fs::path p = root_ / fs::path(std::string(path));
  if (make_parent) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
  }
  return p;
}

bool DirStorage::append(std::string_view path, std::span<const std::uint8_t> data) {
  std::FILE* f = std::fopen(full(path, true).c_str(), "ab");
  if (!f) return false;
  const bool ok = write_all(f, data);
  return std::fclose(f) == 0 && ok;
}

bool DirStorage::write_at(std::string_view path, std::size_t offset,
                          std::span<const std::uint8_t> data) {
  std::FILE* f = std::fopen(full(path, false).c_str(), "r+b");
  if (!f) return false;
  bool ok = std::fseek(f, static_cast<long>(offset), SEEK_SET) == 0 && write_all(f, data);
  return std::fclose(f) == 0 && ok;
}

bool DirStorage::sync(std::string_view path) { return fsync_path(full(path, false)); }

bool DirStorage::truncate(std::string_view path, std::size_t size) {
  std::error_code ec;
  fs::resize_file(full(path, false), size, ec);
  return !ec;
}

std::optional<std::vector<std::uint8_t>> DirStorage::read(std::string_view path) {
  std::FILE* f = std::fopen(full(path, false).c_str(), "rb");
  if (!f) return std::nullopt;
  std::vector<std::uint8_t> out;
  std::uint8_t buf[4096];
  std::size_t n;
  while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) out.insert(out.end(), buf, buf + n);
  const bool err = std::ferror(f) != 0;
  std::fclose(f);
  if (err) return std::nullopt;
  return out;
}

std::optional<std::vector<std::uint8_t>> DirStorage::read_at(std::string_view path,
                                                             std::size_t offset,
                                                             std::size_t len) {
  std::FILE* f = std::fopen(full(path, false).c_str(), "rb");
  if (!f) return std::nullopt;
  std::vector<std::uint8_t> out;
  bool ok = std::fseek(f, 0, SEEK_END) == 0;
  const long end = ok ? std::ftell(f) : -1;
  ok = ok && end >= 0;
  if (ok && offset < static_cast<std::size_t>(end)) {
    out.resize(std::min(len, static_cast<std::size_t>(end) - offset));
    ok = std::fseek(f, static_cast<long>(offset), SEEK_SET) == 0 &&
         std::fread(out.data(), 1, out.size(), f) == out.size();
  }
  std::fclose(f);
  if (!ok) return std::nullopt;
  return out;
}

std::optional<std::size_t> DirStorage::size(std::string_view path) {
  std::error_code ec;
  const auto n = fs::file_size(full(path, false), ec);
  if (ec) return std::nullopt;
  return static_cast<std::size_t>(n);
}

bool DirStorage::write_atomic(std::string_view path, std::span<const std::uint8_t> data) {
  const fs::path dst = full(path, true);
  fs::path tmp = dst;
  tmp += ".tmp";
  std::FILE* f = std::fopen(tmp.c_str(), "wb");
  if (!f) return false;
  bool ok = write_all(f, data) && std::fflush(f) == 0 && ::fsync(::fileno(f)) == 0;
  ok = std::fclose(f) == 0 && ok;
  if (!ok) return false;
  std::error_code ec;
  fs::rename(tmp, dst, ec);
  return !ec;
}

bool DirStorage::rename(std::string_view from, std::string_view to) {
  std::error_code ec;
  fs::rename(full(from, false), full(to, true), ec);
  return !ec;
}

bool DirStorage::remove(std::string_view path) {
  std::error_code ec;
  return fs::remove(full(path, false), ec) && !ec;
}

bool DirStorage::exists(std::string_view path) {
  std::error_code ec;
  return fs::is_regular_file(full(path, false), ec);
}

std::vector<std::string> DirStorage::list(std::string_view dir) {
  std::vector<std::string> out;
  std::error_code ec;
  fs::directory_iterator it(full(dir, false), ec);
  if (ec) return out;
  for (; it != fs::directory_iterator(); it.increment(ec)) {
    if (ec) break;
    if (it->is_regular_file(ec)) out.push_back(it->path().filename().string());
  }
  std::sort(out.begin(), out.end());
  return out;
}

}  // namespace hog
