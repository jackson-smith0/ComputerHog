#include "core/transfer/ride_index.hpp"

#include <cJSON.h>

#include <algorithm>
#include <cmath>
#include <memory>

#include "core/record/fit_scan.hpp"
#include "core/transfer/crc32.hpp"
#include "core/transfer/route_receiver.hpp"

namespace hog {

namespace {

constexpr std::size_t kChunk = 4096;
constexpr std::size_t kTail = 4096;
// A saved ride is a small object; a longer one is not ours and is skipped.
constexpr std::size_t kMaxEntry = 1024;
constexpr const char* kHeader = "{\"version\":1,\"rides\":[\n";
constexpr const char* kFooter = "]}\n";

struct JsonDeleter {
  void operator()(cJSON* j) const { cJSON_Delete(j); }
};
using Json = std::unique_ptr<cJSON, JsonDeleter>;

bool starts_with(std::string_view s, std::string_view p) { return s.substr(0, p.size()) == p; }

std::string base_name(std::string_view path) {
  const auto slash = path.rfind('/');
  return std::string(slash == std::string_view::npos ? path : path.substr(slash + 1));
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

// A whole number in [lo, hi], or nothing. Rejects what would be undefined behaviour to cast.
std::optional<double> whole(const cJSON* o, const char* key, double lo, double hi) {
  const cJSON* v = cJSON_GetObjectItemCaseSensitive(o, key);
  if (!cJSON_IsNumber(v)) return std::nullopt;
  const double d = v->valuedouble;
  if (!std::isfinite(d) || d != std::floor(d) || d < lo || d > hi) return std::nullopt;
  return d;
}

// One saved ride, or nothing if any value is missing or out of range: the ride is then
// described again from its file.
std::optional<RideEntry> parse_entry(const cJSON* it) {
  const cJSON* name = cJSON_GetObjectItemCaseSensitive(it, "name");
  if (!cJSON_IsString(name) || !is_ride_file_name(name->valuestring)) return std::nullopt;
  constexpr double kU32 = 4294967295.0;
  const auto size = whole(it, "size", 0, kU32);
  const auto crc = whole(it, "crc", 0, kU32);
  const auto start = whole(it, "start", 0, 1e12);
  const auto moving = whole(it, "moving_s", 0, kU32);
  const cJSON* dist = cJSON_GetObjectItemCaseSensitive(it, "distance_m");
  const cJSON* synced = cJSON_GetObjectItemCaseSensitive(it, "synced");
  if (!size || !crc || !start || !moving || !cJSON_IsNumber(dist) ||
      !std::isfinite(dist->valuedouble) || dist->valuedouble < 0 || dist->valuedouble > 1e9 ||
      !cJSON_IsBool(synced)) {
    return std::nullopt;
  }
  RideEntry e;
  e.name = name->valuestring;
  e.size = static_cast<std::uint32_t>(*size);
  e.crc = static_cast<std::uint32_t>(*crc);
  e.start_utc = static_cast<std::int64_t>(*start);
  e.distance_m = dist->valuedouble;
  e.moving_s = static_cast<std::uint32_t>(*moving);
  e.synced = cJSON_IsTrue(synced);
  return e;
}

std::string entry_json(const RideEntry& r) {
  Json o(cJSON_CreateObject());
  cJSON_AddStringToObject(o.get(), "name", r.name.c_str());
  cJSON_AddNumberToObject(o.get(), "size", r.size);
  cJSON_AddNumberToObject(o.get(), "crc", r.crc);
  cJSON_AddNumberToObject(o.get(), "start", static_cast<double>(r.start_utc));
  cJSON_AddNumberToObject(o.get(), "distance_m", std::round(r.distance_m * 100) / 100);
  cJSON_AddNumberToObject(o.get(), "moving_s", r.moving_s);
  cJSON_AddBoolToObject(o.get(), "synced", r.synced);
  char* text = cJSON_PrintUnformatted(o.get());
  std::string out = text ? text : "";
  cJSON_free(text);
  return out;
}

}  // namespace

bool is_ride_file_name(std::string_view n) {
  if (n.size() <= 4 || n.size() > transfer::kMaxNameBytes || n.substr(n.size() - 4) != ".fit" ||
      n[0] == '.' || n == "current.fit" || starts_with(n, "unrecovered-")) {
    return false;
  }
  return std::all_of(n.begin(), n.end(), [](char c) {
    return c >= 0x20 && c <= 0x7E && c != '/' && c != '\\' && c != '"';
  });
}

RideEntry describe_ride_bytes(std::string_view path, std::span<const std::uint8_t> file) {
  RideEntry e;
  e.name = base_name(path);
  e.size = static_cast<std::uint32_t>(file.size());
  e.crc = crc32(file);
  read_session(file.subspan(file.size() > kTail ? file.size() - kTail : 0), e);
  return e;
}

std::optional<RideEntry> describe_ride(Storage& st, std::string_view path) {
  const auto size = st.size(path);
  if (!size || *size > 0xFFFFFFFFu) return std::nullopt;
  RideEntry e;
  e.name = base_name(path);
  e.size = static_cast<std::uint32_t>(*size);
  std::uint32_t crc = kCrc32Init;
  for (std::size_t off = 0; off < *size; off += kChunk) {
    const std::size_t want = std::min(kChunk, *size - off);
    const auto chunk = st.read_at(path, off, want);
    if (!chunk || chunk->size() != want) return std::nullopt;
    crc = crc32_update(crc, *chunk);
  }
  e.crc = crc32_final(crc);
  const std::size_t from = *size > kTail ? *size - kTail : 0;
  const auto tail = st.read_at(path, from, kTail);
  if (!tail || tail->size() != *size - from) return std::nullopt;
  read_session(*tail, e);
  return e;
}

// Reads index.json a chunk at a time and parses one ride object at a time, so neither the whole
// file nor a JSON tree of every ride is held at once. Ride objects are found by brace depth, so
// both this version's file (one ride per line) and the earlier one-line file load.
void RideIndex::load() {
  rides_.clear();
  std::string obj;
  int depth = 0;
  bool in_string = false, escaped = false;
  bool skipping = false;  // inside an object too long to be ours
  for (std::size_t off = 0;; off += kChunk) {
    const auto chunk = st_.read_at(kPath, off, kChunk);
    if (!chunk || chunk->empty()) break;
    for (const std::uint8_t b : *chunk) {
      const char c = static_cast<char>(b);
      if (depth >= 2 && !skipping) {
        obj.push_back(c);
        if (obj.size() > kMaxEntry) {
          obj.clear();
          skipping = true;
        }
      }
      if (in_string) {
        if (escaped) {
          escaped = false;
        } else if (c == '\\') {
          escaped = true;
        } else if (c == '"') {
          in_string = false;
        }
        continue;
      }
      if (c == '"') {
        in_string = true;
      } else if (c == '{') {
        if (++depth == 2) {
          obj = "{";
          skipping = false;
        }
      } else if (c == '}' && depth > 0) {
        if (--depth == 1 && !skipping) {
          Json item(cJSON_ParseWithLength(obj.data(), obj.size()));
          if (item) {
            if (auto e = parse_entry(item.get())) rides_.push_back(std::move(*e));
          }
          obj.clear();
        }
      }
    }
    if (chunk->size() < kChunk) break;
  }
  // One entry per name: a hand-edited file could repeat one.
  std::stable_sort(rides_.begin(), rides_.end(),
                   [](const RideEntry& a, const RideEntry& b) { return a.name < b.name; });
  rides_.erase(std::unique(rides_.begin(), rides_.end(),
                           [](const RideEntry& a, const RideEntry& b) { return a.name == b.name; }),
               rides_.end());
  sort();
}

void RideIndex::ensure_loaded() {
  if (!loaded_) {
    load();
    loaded_ = true;
  }
}

std::string RideIndex::to_json() const {
  // Every unsynced ride first (newest first, up to the limit), then the newest synced ones.
  std::vector<bool> pick(rides_.size(), false);
  std::size_t n = 0;
  for (std::size_t i = 0; i < rides_.size() && n < kListMax; ++i) {
    if (!rides_[i].synced) {
      pick[i] = true;
      ++n;
    }
  }
  for (std::size_t i = 0; i < rides_.size() && n < kListMax; ++i) {
    if (rides_[i].synced) {
      pick[i] = true;
      ++n;
    }
  }
  const std::size_t waiting = unsynced();
  const std::size_t unlisted = waiting > kListMax ? waiting - kListMax : 0;
  std::string out = "{\"version\":1,\"more\":" + std::to_string(rides_.size() - n - unlisted) +
                    ",\"unlisted\":" + std::to_string(unlisted) +
                    ",\"pending\":" + std::to_string(pending_) + ",\"rides\":[";
  bool first = true;
  for (std::size_t i = 0; i < rides_.size(); ++i) {
    if (!pick[i]) continue;
    if (!first) out += ',';
    first = false;
    out += entry_json(rides_[i]);
  }
  out += "]}";
  return out;
}

// Writes index.json.new a few kilobytes at a time, then renames it over index.json: a power cut
// leaves the old index or the new one.
bool RideIndex::save() {
  st_.remove(kNewPath);
  std::string buf = kHeader;
  bool ok = true;
  auto flush = [&] {
    if (ok && !buf.empty()) {
      ok = st_.append(kNewPath, std::span(reinterpret_cast<const std::uint8_t*>(buf.data()), buf.size()));
    }
    buf.clear();
  };
  for (std::size_t i = 0; i < rides_.size(); ++i) {
    buf += entry_json(rides_[i]);
    buf += i + 1 < rides_.size() ? ",\n" : "\n";
    if (buf.size() >= kChunk) flush();
  }
  buf += kFooter;
  flush();
  ok = ok && st_.sync(kNewPath) && st_.rename(kNewPath, kPath);
  if (!ok) st_.remove(kNewPath);
  return ok;
}

void RideIndex::sort() {
  std::stable_sort(rides_.begin(), rides_.end(), [](const RideEntry& a, const RideEntry& b) {
    return a.start_utc != b.start_utc ? a.start_utc > b.start_utc : a.name > b.name;
  });
}

const std::vector<RideEntry>& RideIndex::refresh() {
  ensure_loaded();
  const std::vector<std::string> files = st_.list("rides");  // sorted
  bool changed = false;
  const auto gone = std::remove_if(rides_.begin(), rides_.end(), [&](const RideEntry& r) {
    return !std::binary_search(files.begin(), files.end(), r.name);
  });
  if (gone != rides_.end()) {
    rides_.erase(gone, rides_.end());
    changed = true;
  }
  std::erase_if(unreadable_, [&](const Unreadable& u) {
    return !std::binary_search(files.begin(), files.end(), u.name);
  });
  // Rides by name, to walk alongside the sorted file list.
  std::vector<std::size_t> by_name(rides_.size());
  for (std::size_t i = 0; i < by_name.size(); ++i) by_name[i] = i;
  std::sort(by_name.begin(), by_name.end(),
            [&](std::size_t a, std::size_t b) { return rides_[a].name < rides_[b].name; });
  std::vector<bool> drop(rides_.size(), false);
  std::vector<RideEntry> added;
  std::size_t read = 0;
  pending_ = 0;
  std::size_t k = 0;
  for (const auto& f : files) {
    if (!is_ride_file_name(f)) continue;
    while (k < by_name.size() && rides_[by_name[k]].name < f) ++k;
    const bool known = k < by_name.size() && rides_[by_name[k]].name == f;
    const std::string path = "rides/" + f;
    const auto size = st_.size(path);
    if (known) {
      // A ride already on Strava is never read again. Any other is described again if its size
      // changed, so a stale entry cannot stop it from syncing.
      const RideEntry& r = rides_[by_name[k]];
      if (r.synced || (size && *size == r.size)) continue;
    }
    // A ride that could not be read is left alone until its file changes.
    const auto bad = std::find_if(unreadable_.begin(), unreadable_.end(),
                                  [&](const Unreadable& u) { return u.name == f; });
    if (bad != unreadable_.end()) {
      if (bad->size == size) {
        if (known) {
          drop[by_name[k]] = true;
          changed = true;
        }
        continue;
      }
      unreadable_.erase(bad);
    }
    if (read >= kDescribeBudget) {
      // Not read yet. A known ride whose file changed is left out of LIST until it is read
      // again, so GET never sends its old size and CRC.
      if (known) {
        drop[by_name[k]] = true;
        changed = true;
      }
      ++pending_;
      continue;
    }
    read += size.value_or(0);
    auto e = describe_ride(st_, path);
    if (!e) unreadable_.push_back({f, size});
    if (known) {
      if (e) {
        rides_[by_name[k]] = std::move(*e);
      } else {
        drop[by_name[k]] = true;  // its file no longer matches it
      }
      changed = true;
    } else if (e) {
      added.push_back(std::move(*e));
      changed = true;
    }
  }
  if (std::find(drop.begin(), drop.end(), true) != drop.end()) {
    std::vector<RideEntry> kept;
    for (std::size_t i = 0; i < rides_.size(); ++i) {
      if (!drop[i]) kept.push_back(std::move(rides_[i]));
    }
    rides_ = std::move(kept);
  }
  for (auto& e : added) rides_.push_back(std::move(e));
  sort();
  if (changed) save();
  return rides_;
}

std::optional<RideEntry> RideIndex::current(std::string_view name) {
  ensure_loaded();
  const auto it = std::find_if(rides_.begin(), rides_.end(),
                               [&](const RideEntry& r) { return r.name == name; });
  if (it != rides_.end() && it->synced) return *it;
  if (!is_ride_file_name(name)) return std::nullopt;
  const std::string path = "rides/" + std::string(name);
  const auto size = st_.size(path);
  if (!size) return std::nullopt;
  if (it != rides_.end() && *size == it->size) return *it;
  // Changed since it was described, or not described yet: read this one ride.
  const auto bad = std::find_if(unreadable_.begin(), unreadable_.end(),
                                [&](const Unreadable& u) { return u.name == name; });
  if (bad != unreadable_.end() && bad->size == size) return std::nullopt;
  auto e = describe_ride(st_, path);
  if (!e) {
    if (bad == unreadable_.end()) unreadable_.push_back({std::string(name), size});
    else bad->size = size;
    if (it != rides_.end()) {
      rides_.erase(it);
      save();
    }
    return std::nullopt;
  }
  if (bad != unreadable_.end()) unreadable_.erase(bad);
  if (it != rides_.end()) {
    *it = *e;
  } else {
    rides_.push_back(*e);
  }
  sort();
  save();
  return e;
}

void RideIndex::add(RideEntry e) {
  ensure_loaded();
  if (!is_ride_file_name(e.name)) return;
  std::erase_if(unreadable_, [&](const Unreadable& u) { return u.name == e.name; });
  const auto it = std::find_if(rides_.begin(), rides_.end(),
                               [&](const RideEntry& r) { return r.name == e.name; });
  if (it != rides_.end()) {
    *it = std::move(e);
  } else {
    rides_.push_back(std::move(e));
  }
  sort();
  save();
}

bool RideIndex::mark_synced(std::string_view name) {
  ensure_loaded();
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
