#include "platform/cc700pro/main/fat_storage.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>

namespace hog {

namespace {

bool write_all(std::FILE* f, std::span<const std::uint8_t> data) {
  return data.empty() || std::fwrite(data.data(), 1, data.size(), f) == data.size();
}

bool is_file(const std::string& p) {
  struct stat st {};
  return ::stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

bool is_dir(const std::string& p) {
  struct stat st {};
  return ::stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

// mkdir -p for every folder above the last '/'.
void make_parents(const std::string& p) {
  for (std::size_t i = 1; i < p.size(); ++i) {
    if (p[i] != '/') continue;
    const std::string dir = p.substr(0, i);
    if (!is_dir(dir)) ::mkdir(dir.c_str(), 0775);
  }
}

bool ends_with(const std::string& s, std::string_view tail) {
  return s.size() >= tail.size() && s.compare(s.size() - tail.size(), tail.size(), tail) == 0;
}

bool sync_file(std::FILE* f) { return std::fflush(f) == 0 && ::fsync(::fileno(f)) == 0; }

}  // namespace

FatStorage::FatStorage(std::string root) : root_(std::move(root)) {
  while (root_.size() > 1 && root_.back() == '/') root_.pop_back();
  make_parents(root_ + "/");
}

std::string FatStorage::full(std::string_view path, bool make_parent) {
  std::string p = root_ + "/" + std::string(path);
  if (make_parent) make_parents(p);
  // A write_atomic cut short between its two renames: the new file is complete (it was synced
  // before either rename), so finish the swap.
  if (!is_file(p)) {
    const std::string tmp = p + ".tmp";
    const std::string old = p + ".old";
    if (is_file(tmp) && is_file(old) && std::rename(tmp.c_str(), p.c_str()) == 0) {
      std::remove(old.c_str());
    }
  }
  return p;
}

bool FatStorage::append(std::string_view path, std::span<const std::uint8_t> data) {
  const std::lock_guard<std::recursive_mutex> lock(mu_);
  std::FILE* f = std::fopen(full(path, true).c_str(), "ab");
  if (!f) return false;
  const bool ok = write_all(f, data);
  return std::fclose(f) == 0 && ok;
}

bool FatStorage::write_at(std::string_view path, std::size_t offset,
                          std::span<const std::uint8_t> data) {
  const std::lock_guard<std::recursive_mutex> lock(mu_);
  std::FILE* f = std::fopen(full(path, false).c_str(), "r+b");
  if (!f) return false;
  const bool ok = std::fseek(f, static_cast<long>(offset), SEEK_SET) == 0 && write_all(f, data);
  return std::fclose(f) == 0 && ok;
}

bool FatStorage::sync(std::string_view path) {
  const std::lock_guard<std::recursive_mutex> lock(mu_);
  const int fd = ::open(full(path, false).c_str(), O_RDWR);
  if (fd < 0) return false;
  const bool ok = ::fsync(fd) == 0;
  return ::close(fd) == 0 && ok;
}

bool FatStorage::truncate(std::string_view path, std::size_t size) {
  const std::lock_guard<std::recursive_mutex> lock(mu_);
  return ::truncate(full(path, false).c_str(), static_cast<off_t>(size)) == 0;
}

std::optional<std::vector<std::uint8_t>> FatStorage::read(std::string_view path) {
  const std::lock_guard<std::recursive_mutex> lock(mu_);
  std::FILE* f = std::fopen(full(path, false).c_str(), "rb");
  if (!f) return std::nullopt;
  std::vector<std::uint8_t> out;
  // One block of exactly the file's size: growing by doubling would need about three times
  // a big file's size at the peak (route files run to megabytes).
  if (std::fseek(f, 0, SEEK_END) == 0) {
    const long end = std::ftell(f);
    if (end > 0) out.reserve(static_cast<std::size_t>(end));
    std::fseek(f, 0, SEEK_SET);
  }
  std::uint8_t buf[4096];
  std::size_t n;
  while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) out.insert(out.end(), buf, buf + n);
  const bool err = std::ferror(f) != 0;
  std::fclose(f);
  if (err) return std::nullopt;
  return out;
}

std::optional<std::vector<std::uint8_t>> FatStorage::read_at(std::string_view path,
                                                             std::size_t offset, std::size_t len) {
  const std::lock_guard<std::recursive_mutex> lock(mu_);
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

std::optional<std::size_t> FatStorage::size(std::string_view path) {
  const std::lock_guard<std::recursive_mutex> lock(mu_);
  struct stat st {};
  if (::stat(full(path, false).c_str(), &st) != 0 || !S_ISREG(st.st_mode)) return std::nullopt;
  return static_cast<std::size_t>(st.st_size);
}

bool FatStorage::write_atomic(std::string_view path, std::span<const std::uint8_t> data) {
  const std::lock_guard<std::recursive_mutex> lock(mu_);
  const std::string dst = full(path, true);
  const std::string tmp = dst + ".tmp";
  const std::string old = dst + ".old";
  // A stale .old (left by a cut after the swap) must go before .tmp is rewritten, or a cut in
  // the middle of this write would leave the pair that full() reads as a finished swap.
  if (is_file(old) && std::remove(old.c_str()) != 0) return false;
  std::FILE* f = std::fopen(tmp.c_str(), "wb");
  if (!f) return false;
  bool ok = write_all(f, data) && sync_file(f);
  ok = std::fclose(f) == 0 && ok;
  if (!ok) return false;
  const bool had_old = is_file(dst);
  if (had_old && std::rename(dst.c_str(), old.c_str()) != 0) return false;
  if (std::rename(tmp.c_str(), dst.c_str()) != 0) {
    if (had_old) std::rename(old.c_str(), dst.c_str());
    return false;
  }
  if (had_old) std::remove(old.c_str());
  return true;
}

bool FatStorage::rename(std::string_view from, std::string_view to) {
  const std::lock_guard<std::recursive_mutex> lock(mu_);
  const std::string src = full(from, false);
  const std::string dst = full(to, true);
  if (!is_file(src)) return false;
  if (is_file(dst) && std::remove(dst.c_str()) != 0) return false;  // FAT will not replace
  return std::rename(src.c_str(), dst.c_str()) == 0;
}

bool FatStorage::remove(std::string_view path) {
  const std::lock_guard<std::recursive_mutex> lock(mu_);
  const std::string p = full(path, false);
  const bool ok = is_file(p) && std::remove(p.c_str()) == 0;
  // Leftovers of an interrupted write_atomic go with the file, so they cannot come back as it.
  std::remove((p + ".tmp").c_str());
  std::remove((p + ".old").c_str());
  return ok;
}

bool FatStorage::exists(std::string_view path) {
  const std::lock_guard<std::recursive_mutex> lock(mu_);
  return is_file(full(path, false));
}

std::vector<std::string> FatStorage::list(std::string_view dir) {
  const std::lock_guard<std::recursive_mutex> lock(mu_);
  std::vector<std::string> out;
  std::string d = root_ + "/" + std::string(dir);
  DIR* h = ::opendir(d.c_str());
  if (!h) return out;
  while (const dirent* e = ::readdir(h)) {
    const std::string name = e->d_name;
    if (name == "." || name == "..") continue;
    if (ends_with(name, ".tmp") || ends_with(name, ".old")) continue;  // write_atomic's own
    if (is_file(d + "/" + name)) out.push_back(name);
  }
  ::closedir(h);
  std::sort(out.begin(), out.end());
  return out;
}

}  // namespace hog
