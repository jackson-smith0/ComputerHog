#include "core/nav/rwgps_sync.hpp"

#include <cJSON.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>

#include "core/nav/course.hpp"

namespace hog {
namespace {

struct JsonDeleter {
  void operator()(cJSON* j) const { cJSON_Delete(j); }
};
using Json = std::unique_ptr<cJSON, JsonDeleter>;

struct TextDeleter {
  void operator()(char* p) const { cJSON_free(p); }
};

Json parse(std::string_view text) { return Json(cJSON_ParseWithLength(text.data(), text.size())); }

std::string str(const cJSON* obj, const char* key) {
  const cJSON* item = cJSON_GetObjectItemCaseSensitive(obj, key);
  return cJSON_IsString(item) ? item->valuestring : std::string();
}

std::string print(const cJSON* j) {
  const std::unique_ptr<char, TextDeleter> text(cJSON_PrintUnformatted(j));
  return text ? std::string(text.get()) + "\n" : std::string();
}

std::span<const std::uint8_t> bytes_of(std::string_view s) {
  return {reinterpret_cast<const std::uint8_t*>(s.data()), s.size()};
}

std::optional<std::string> read_text(Storage& st, const char* path) {
  const auto b = st.read(path);
  if (!b) return std::nullopt;
  return std::string(b->begin(), b->end());
}

// The relay's {"error": "..."} or a plain description of the status.
std::string error_of(const HttpResponse& r) {
  if (!r.ok) return r.error.empty() ? "No connection" : r.error;
  if (const Json j = parse(r.body); j && cJSON_IsObject(j.get())) {
    const std::string e = str(j.get(), "error");
    if (!e.empty()) return e;
  }
  if (r.status == 401) return "Ride with GPS signed you out. Sign in again.";
  if (r.status == 403) return "The relay refused the unit. Check the relay address.";
  return "The relay answered " + std::to_string(r.status);
}

}  // namespace

std::string normalize_relay(std::string_view typed) {
  std::string s(typed);
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
  std::size_t first = 0;
  while (first < s.size() && std::isspace(static_cast<unsigned char>(s[first]))) ++first;
  s = s.substr(first);
  while (!s.empty() && s.back() == '/') s.pop_back();
  if (s.empty()) return {};
  if (s.rfind("http://", 0) == 0) return {};
  if (s.rfind("https://", 0) != 0) s = "https://" + s;
  const std::string host = s.substr(8);
  if (host.empty() || host.find('.') == std::string::npos ||
      host.find_first_of(" ?#") != std::string::npos) {
    return {};
  }
  return s;
}

std::optional<RwgpsAccount> parse_rwgps_account(std::string_view json) {
  const Json j = parse(json);
  if (!j || !cJSON_IsObject(j.get())) return std::nullopt;
  RwgpsAccount a;
  a.relay = normalize_relay(str(j.get(), "relay"));
  a.token = str(j.get(), "token");
  if (a.relay.empty() || a.token.empty()) return std::nullopt;
  a.oauth = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(j.get(), "oauth"));
  a.user_name = str(j.get(), "user_name");
  const cJSON* auto_sync = cJSON_GetObjectItemCaseSensitive(j.get(), "auto_sync");
  a.auto_sync = !cJSON_IsFalse(auto_sync);
  const cJSON* last = cJSON_GetObjectItemCaseSensitive(j.get(), "last_sync_utc");
  if (cJSON_IsNumber(last) && last->valuedouble > 0) a.last_sync_utc = static_cast<std::int64_t>(last->valuedouble);
  return a;
}

std::string write_rwgps_account(const RwgpsAccount& a) {
  const Json j(cJSON_CreateObject());
  cJSON_AddStringToObject(j.get(), "relay", a.relay.c_str());
  cJSON_AddStringToObject(j.get(), "token", a.token.c_str());
  cJSON_AddBoolToObject(j.get(), "oauth", a.oauth);
  cJSON_AddStringToObject(j.get(), "user_name", a.user_name.c_str());
  cJSON_AddBoolToObject(j.get(), "auto_sync", a.auto_sync);
  if (a.last_sync_utc) cJSON_AddNumberToObject(j.get(), "last_sync_utc", static_cast<double>(*a.last_sync_utc));
  return print(j.get());
}

std::string rwgps_account_problem(std::string_view json) {
  const Json j = parse(json);
  if (!j || !cJSON_IsObject(j.get())) return "not a Ride with GPS sign-in";
  if (normalize_relay(str(j.get(), "relay")).empty()) return "the relay address must start with https://";
  if (str(j.get(), "token").empty()) return "no Ride with GPS token";
  return {};
}

std::vector<SyncedRoute> parse_synced_routes(std::string_view json) {
  std::vector<SyncedRoute> out;
  const Json j = parse(json);
  const cJSON* routes = j ? cJSON_GetObjectItemCaseSensitive(j.get(), "routes") : nullptr;
  const cJSON* r = nullptr;
  cJSON_ArrayForEach(r, routes) {
    const cJSON* id = cJSON_GetObjectItemCaseSensitive(r, "id");
    if (!cJSON_IsNumber(id)) continue;
    SyncedRoute s;
    s.id = static_cast<std::int64_t>(id->valuedouble);
    s.updated_at = str(r, "updated_at");
    s.path = str(r, "path");
    s.fresh = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(r, "fresh"));
    out.push_back(std::move(s));
  }
  return out;
}

std::string write_synced_routes(const std::vector<SyncedRoute>& routes) {
  const Json j(cJSON_CreateObject());
  cJSON* arr = cJSON_AddArrayToObject(j.get(), "routes");
  for (const SyncedRoute& s : routes) {
    cJSON* r = cJSON_CreateObject();
    cJSON_AddNumberToObject(r, "id", static_cast<double>(s.id));
    cJSON_AddStringToObject(r, "updated_at", s.updated_at.c_str());
    cJSON_AddStringToObject(r, "path", s.path.c_str());
    if (s.fresh) cJSON_AddBoolToObject(r, "fresh", true);
    cJSON_AddItemToArray(arr, r);
  }
  return print(j.get());
}

// Status ------------------------------------------------------------------------------------

void RwgpsSync::set(const RwgpsStatus& s) {
  const std::lock_guard<std::mutex> lock(mu_);
  status_ = s;
}

RwgpsStatus RwgpsSync::status() const {
  const std::lock_guard<std::mutex> lock(mu_);
  return status_;
}

void RwgpsSync::begin(RwgpsStatus::Stage stage) {
  RwgpsStatus s;
  s.stage = stage;
  set(s);
}

void RwgpsSync::clear_result() {
  const std::lock_guard<std::mutex> lock(mu_);
  if (!rwgps_busy(status_.stage)) status_ = RwgpsStatus{};
}

void RwgpsSync::show(const RwgpsStatus& s) { set(s); }

void RwgpsSync::fail(const std::string& why) {
  RwgpsStatus s = status();
  s.stage = RwgpsStatus::Stage::kFailed;
  s.message = why;
  set(s);
}

// Account and the list of synced routes -----------------------------------------------------

std::optional<RwgpsAccount> RwgpsSync::account() {
  const auto text = read_text(st_, kAccountFile);
  return text ? parse_rwgps_account(*text) : std::nullopt;
}

bool RwgpsSync::save_account(const RwgpsAccount& a) {
  return st_.write_atomic(kAccountFile, bytes_of(write_rwgps_account(a)));
}

void RwgpsSync::sign_out() {
  st_.remove(kAccountFile);
  clear_result();
}

std::set<std::string> RwgpsSync::fresh_paths() {
  std::set<std::string> out;
  const auto text = read_text(st_, kRoutesFile);
  if (!text) return out;
  for (const SyncedRoute& s : parse_synced_routes(*text)) {
    if (s.fresh) out.insert(s.path);
  }
  return out;
}

void RwgpsSync::mark_seen(const std::string& path) {
  const std::lock_guard<std::mutex> lock(files_mu_);  // a sync may be adding a route meanwhile
  const auto text = read_text(st_, kRoutesFile);
  if (!text) return;
  std::vector<SyncedRoute> routes = parse_synced_routes(*text);
  bool changed = false;
  for (SyncedRoute& s : routes) {
    if (s.path == path && s.fresh) {
      s.fresh = false;
      changed = true;
    }
  }
  if (changed) st_.write_atomic(kRoutesFile, bytes_of(write_synced_routes(routes)));
}

void RwgpsSync::forget_path(const std::string& path) { mark_seen(path); }

// Work --------------------------------------------------------------------------------------

HttpRequest RwgpsSync::request(const RwgpsAccount& a, const std::string& sub, std::size_t max_bytes) const {
  HttpRequest r;
  r.url = a.relay + "/rwgps/api/" + sub;
  r.headers.emplace_back("Authorization", (a.oauth ? "Bearer " : "Token ") + a.token);
  r.max_bytes = max_bytes;
  return r;
}

HttpResponse RwgpsSync::get(const RwgpsAccount& a, const std::string& sub, std::size_t max_bytes) {
  return http_.send(request(a, sub, max_bytes));
}

void RwgpsSync::login(const std::string& relay, const std::string& email, const std::string& password) {
  begin(RwgpsStatus::Stage::kSigningIn);
  const std::string base = normalize_relay(relay);
  if (base.empty()) {
    fail("The relay address must start with https://");
    return;
  }
  const Json body(cJSON_CreateObject());
  cJSON_AddStringToObject(body.get(), "email", email.c_str());
  cJSON_AddStringToObject(body.get(), "password", password.c_str());
  HttpRequest r;
  r.method = "POST";
  r.url = base + "/rwgps/login";
  r.headers.emplace_back("Content-Type", "application/json");
  r.body = print(body.get());
  const HttpResponse res = http_.send(r);
  if (!res.ok || res.status != 200) {
    fail(error_of(res));
    return;
  }
  const Json j = parse(res.body);
  RwgpsAccount a;
  a.relay = base;
  a.token = j ? str(j.get(), "token") : std::string();
  a.user_name = j ? str(j.get(), "user_name") : std::string();
  if (a.token.empty()) {
    fail("The relay sent something unexpected");
    return;
  }
  if (const auto old = account()) a.auto_sync = old->auto_sync;
  if (!save_account(a)) {
    fail("Could not save the sign-in");
    return;
  }
  RwgpsStatus s;
  s.stage = RwgpsStatus::Stage::kDone;
  s.signed_in_now = true;
  set(s);
}

void RwgpsSync::sync(const std::atomic<bool>* cancel) {
  begin(RwgpsStatus::Stage::kSyncing);
  const std::optional<RwgpsAccount> a = account();
  if (!a) {
    fail("Sign in to Ride with GPS first");
    return;
  }
  const HttpResponse list = get(*a, "collections/pinned.json", 256 * 1024);
  if (!list.ok || list.status != 200) {
    fail(error_of(list));
    return;
  }
  const Json j = parse(list.body);
  const cJSON* coll = j ? cJSON_GetObjectItemCaseSensitive(j.get(), "collection") : nullptr;
  const cJSON* routes = coll ? cJSON_GetObjectItemCaseSensitive(coll, "routes") : nullptr;
  if (!cJSON_IsArray(routes)) {
    fail("Ride with GPS sent something unexpected");
    return;
  }
  struct Pinned {
    std::int64_t id;
    std::string name, updated_at;
  };
  std::vector<Pinned> pinned;
  const cJSON* r = nullptr;
  cJSON_ArrayForEach(r, routes) {
    const cJSON* id = cJSON_GetObjectItemCaseSensitive(r, "id");
    if (!cJSON_IsNumber(id) || pinned.size() >= kMaxRoutes) continue;
    pinned.push_back({static_cast<std::int64_t>(id->valuedouble), str(r, "name"), str(r, "updated_at")});
  }

  std::vector<SyncedRoute> known;
  if (const auto text = read_text(st_, kRoutesFile)) known = parse_synced_routes(*text);
  RwgpsStatus s = status();
  s.total = static_cast<int>(pinned.size());
  set(s);
  for (const Pinned& p : pinned) {
    if (cancel != nullptr && cancel->load()) {
      fail("Stopped");
      return;
    }
    auto it = std::find_if(known.begin(), known.end(), [&](const SyncedRoute& k) { return k.id == p.id; });
    // Downloaded before and not changed since: nothing to do, even if the rider deleted it here.
    const bool changed = it != known.end() && !p.updated_at.empty() && it->updated_at != p.updated_at;
    if (it != known.end() && !changed) {
      ++s.done;
      set(s);
      continue;
    }
    s.current = p.name.empty() ? "Route " + std::to_string(p.id) : p.name;
    set(s);
    // The file goes to storage as it arrives, not into one growing string: a long route's
    // TCX runs to megabytes, and growing a string that big needs half as much again on top.
    st_.remove(kPartPath);
    bool stored = true;
    HttpRequest req = request(*a, "routes/" + std::to_string(p.id) + ".tcx", kMaxTcxBytes);
    bool stopped = false;
    req.on_body = [&](const char* d, std::size_t n) {
      if (cancel != nullptr && cancel->load()) {
        stopped = true;  // a ride started: don't wait for a long route to finish
        return false;
      }
      stored = stored && st_.append(kPartPath, {reinterpret_cast<const std::uint8_t*>(d), n});
      return stored;
    };
    HttpResponse tcx = http_.send(req);
    if (tcx.ok && !tcx.body.empty() && tcx.status == 200) {  // a client that ignores on_body
      stored = stored && st_.append(kPartPath, bytes_of(tcx.body));
    }
    std::optional<std::vector<std::uint8_t>> file;
    if (tcx.ok && tcx.status == 200 && stored) {
      // Reading it back and parsing needs it whole in memory: a file too big for what is
      // free is skipped (counted as failed), never a crash.
      const std::size_t size = st_.size(kPartPath).value_or(0);
      if (!fits_ || fits_(size)) file = st_.read_at(kPartPath, 0, size);  // exactly one block
    }
    st_.remove(kPartPath);
    if (stopped) {
      fail("Stopped");
      return;
    }
    if (!stored) {
      fail("Could not save " + s.current);  // storage full: the next routes would fail too
      return;
    }
    const std::span<const std::uint8_t> data =
        file ? std::span<const std::uint8_t>(*file) : std::span<const std::uint8_t>();
    std::optional<Course> course;
    if (file) course = parse_course(data, s.current);
    if (!course) {
      // A sign-out stops the whole sync; one bad route only skips it.
      if (tcx.ok && tcx.status == 401) {
        fail(error_of(tcx));
        return;
      }
      ++s.failed;
      ++s.done;
      set(s);
      continue;
    }
    const bool update = it != known.end() && st_.exists(it->path);
    std::optional<std::string> saved;
    if (update) {
      if (st_.write_atomic(it->path, data)) saved = it->path;
    } else {
      saved = lib_.save_new(course->name, CourseFormat::kTcx, data);
    }
    if (!saved) {
      fail("Could not save " + s.current);
      return;
    }
    ++(update ? s.updated : s.added);
    // Saved after each route, so a dropped connection keeps what already came down. Read
    // again first: the rider may have opened or deleted a route meanwhile (mark_seen).
    {
      const std::lock_guard<std::mutex> lock(files_mu_);
      std::vector<SyncedRoute> now;
      if (const auto text = read_text(st_, kRoutesFile)) now = parse_synced_routes(*text);
      auto here = std::find_if(now.begin(), now.end(), [&](const SyncedRoute& k) { return k.id == p.id; });
      if (here == now.end()) {
        now.push_back({p.id, p.updated_at, *saved, true});
      } else {
        here->updated_at = p.updated_at;
        here->path = *saved;
        here->fresh = true;
      }
      st_.write_atomic(kRoutesFile, bytes_of(write_synced_routes(now)));
    }
    ++s.done;
    set(s);
  }
  s.stage = RwgpsStatus::Stage::kDone;
  s.current.clear();
  set(s);
}

}  // namespace hog
