#include "core/transfer/ride_index.hpp"

#include <cJSON.h>

#include <algorithm>
#include <cmath>
#include <memory>

#include "core/record/fit_scan.hpp"
#include "core/transfer/crc32.hpp"

namespace hog {

namespace {

constexpr std::size_t kChunk = 4096;
constexpr std::size_t kTail = 4096;

struct JsonDeleter {
  void operator()(cJSON* j) const { cJSON_Delete(j); }
};
using Json = std::unique_ptr<cJSON, JsonDeleter>;

bool listed(std::string_view name) {
  return name.size() > 4 && name.substr(name.size() - 4) == ".fit" && name != "current.fit";
}

// The session message is near the end of the file. Finds its definition in the tail and parses
// from there, behind a made-up header so fit_scan accepts it.
void read_session(std::span<const std::uint8_t> tail, RideEntry& e) {
  if (tail.size() < 7) return;
  for (std::size_t i = tail.size() - 5; i-- > 0;) {
    const std::uint8_t h = tail[i];
    if ((h & 0xF0) != 0x40 || tail[i + 1] != 0 || tail[i + 2] != 0 || tail[i + 3] != 18 ||
        tail[i + 4] != 0) {
      continue;
    }
    std::vector<std::uint8_t> buf = {14, 0x20, 0, 0, 0, 0, 0, 0, '.', 'F', 'I', 'T', 0, 0};
    buf.insert(buf.end(), tail.begin() + static_cast<std::ptrdiff_t>(i), tail.end() - 2);
    const FitScan s = fit_scan(buf);
    if (s.sessions == 0) continue;
    e.distance_m = s.session_distance_m;
    e.start_utc = s.session_start_unix_s.value_or(0);
    e.moving_s = static_cast<std::uint32_t>(std::lround(s.session_timer_s));
    return;
  }
}

}  // namespace

RideEntry describe_ride(Storage& st, std::string_view path) {
  RideEntry e;
  const auto slash = path.rfind('/');
  e.name = std::string(slash == std::string_view::npos ? path : path.substr(slash + 1));
  const std::size_t size = st.size(path).value_or(0);
  e.size = static_cast<std::uint32_t>(size);
  std::uint32_t crc = kCrc32Init;
  for (std::size_t off = 0; off < size; off += kChunk) {
    const auto chunk = st.read_at(path, off, kChunk);
    if (!chunk || chunk->empty()) break;
    crc = crc32_update(crc, *chunk);
  }
  e.crc = crc32_final(crc);
  const std::size_t from = size > kTail ? size - kTail : 0;
  if (const auto tail = st.read_at(path, from, kTail)) read_session(*tail, e);
  return e;
}

void RideIndex::load() {
  rides_.clear();
  const auto bytes = st_.read(kPath);
  if (!bytes) return;
  Json root(cJSON_ParseWithLength(reinterpret_cast<const char*>(bytes->data()), bytes->size()));
  const cJSON* list = root ? cJSON_GetObjectItemCaseSensitive(root.get(), "rides") : nullptr;
  if (!cJSON_IsArray(list)) return;
  const cJSON* it = nullptr;
  cJSON_ArrayForEach(it, list) {
    const cJSON* name = cJSON_GetObjectItemCaseSensitive(it, "name");
    if (!cJSON_IsString(name) || !listed(name->valuestring)) continue;
    auto num = [it](const char* k) {
      const cJSON* v = cJSON_GetObjectItemCaseSensitive(it, k);
      return cJSON_IsNumber(v) ? v->valuedouble : 0.0;
    };
    RideEntry e;
    e.name = name->valuestring;
    e.size = static_cast<std::uint32_t>(num("size"));
    e.crc = static_cast<std::uint32_t>(num("crc"));
    e.start_utc = static_cast<std::int64_t>(num("start"));
    e.distance_m = num("distance_m");
    e.moving_s = static_cast<std::uint32_t>(num("moving_s"));
    e.synced = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(it, "synced"));
    rides_.push_back(std::move(e));
  }
}

std::string RideIndex::to_json() const {
  Json root(cJSON_CreateObject());
  cJSON_AddNumberToObject(root.get(), "version", 1);
  cJSON* list = cJSON_AddArrayToObject(root.get(), "rides");
  for (const auto& r : rides_) {
    cJSON* o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "name", r.name.c_str());
    cJSON_AddNumberToObject(o, "size", r.size);
    cJSON_AddNumberToObject(o, "crc", r.crc);
    cJSON_AddNumberToObject(o, "start", static_cast<double>(r.start_utc));
    cJSON_AddNumberToObject(o, "distance_m", std::round(r.distance_m * 100) / 100);
    cJSON_AddNumberToObject(o, "moving_s", r.moving_s);
    cJSON_AddBoolToObject(o, "synced", r.synced);
    cJSON_AddItemToArray(list, o);
  }
  char* text = cJSON_PrintUnformatted(root.get());
  std::string out = text ? text : "";
  cJSON_free(text);
  return out;
}

bool RideIndex::save() {
  const std::string text = to_json();
  return st_.write_atomic(
      kPath, std::span(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
}

const std::vector<RideEntry>& RideIndex::refresh() {
  if (!loaded_) {
    load();
    loaded_ = true;
  }
  const std::vector<std::string> files = st_.list("rides");
  bool changed = false;
  const auto gone = std::remove_if(rides_.begin(), rides_.end(), [&](const RideEntry& r) {
    return !std::binary_search(files.begin(), files.end(), r.name);
  });
  if (gone != rides_.end()) {
    rides_.erase(gone, rides_.end());
    changed = true;
  }
  for (const auto& f : files) {
    if (!listed(f)) continue;
    const bool known = std::any_of(rides_.begin(), rides_.end(),
                                   [&](const RideEntry& r) { return r.name == f; });
    if (known) continue;
    rides_.push_back(describe_ride(st_, "rides/" + f));
    changed = true;
  }
  std::stable_sort(rides_.begin(), rides_.end(), [](const RideEntry& a, const RideEntry& b) {
    return a.start_utc != b.start_utc ? a.start_utc > b.start_utc : a.name > b.name;
  });
  if (changed) save();
  return rides_;
}

bool RideIndex::mark_synced(std::string_view name) {
  for (auto& r : rides_) {
    if (r.name != name) continue;
    if (!r.synced) {
      r.synced = true;
      save();
    }
    return true;
  }
  return false;
}

std::size_t RideIndex::unsynced() const {
  return static_cast<std::size_t>(
      std::count_if(rides_.begin(), rides_.end(), [](const RideEntry& r) { return !r.synced; }));
}

}  // namespace hog
