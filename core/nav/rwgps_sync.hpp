#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <span>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "core/nav/route_library.hpp"
#include "hal/http_client.hpp"
#include "hal/storage.hpp"

// Ride with GPS route sync on the unit: the rider's pinned routes come down over Wi-Fi through
// their own relay (tools/strava_relay), which adds the API key. The unit signs in either with a
// token the phone page hands over, or with email and password typed once (the relay swaps them
// for a token; the unit keeps only the token).
namespace hog {

struct RwgpsAccount {
  std::string relay;      // https://computerhog-relay.<name>.workers.dev
  std::string token;
  bool oauth = false;     // the phone page's OAuth token ("Bearer"), else an auth token ("Token")
  std::string user_name;  // for "Signed in as ..."
  bool auto_sync = true;  // sync when the route list opens
  std::optional<std::int64_t> last_sync_utc;
};

// rwgps.json. nullopt when it is missing a relay or token, or is not JSON.
std::optional<RwgpsAccount> parse_rwgps_account(std::string_view json);
std::string write_rwgps_account(const RwgpsAccount& a);
// Why a rwgps.json from the phone can't be used, empty when it can.
std::string rwgps_account_problem(std::string_view json);

// What the last sync brought down: one entry per Ride with GPS route on the unit.
struct SyncedRoute {
  std::int64_t id = 0;
  std::string updated_at;  // as Ride with GPS gives it; a change means download again
  std::string path;        // routes/...
  bool fresh = false;      // "New" in the list until its details are opened
};
std::vector<SyncedRoute> parse_synced_routes(std::string_view json);
std::string write_synced_routes(const std::vector<SyncedRoute>& routes);

struct RwgpsStatus {
  enum class Stage { kIdle, kSigningIn, kSyncing, kDone, kFailed };
  Stage stage = Stage::kIdle;
  bool signed_in_now = false;  // kDone after a sign-in (not a sync)
  int done = 0;                // routes checked so far
  int total = 0;               // pinned routes
  std::string current;         // the route coming down
  int added = 0, updated = 0, failed = 0;
  std::string message;         // why it failed
};

inline bool rwgps_busy(RwgpsStatus::Stage s) {
  return s == RwgpsStatus::Stage::kSigningIn || s == RwgpsStatus::Stage::kSyncing;
}

class RwgpsSync {
 public:
  static constexpr const char* kAccountFile = "rwgps.json";
  static constexpr const char* kRoutesFile = "rwgps_routes.json";
  static constexpr std::size_t kMaxRoutes = 100;  // pinned routes looked at, at most
  static constexpr const char* kPartPath = "rwgps.part";  // a route coming down
  static constexpr std::size_t kMaxTcxBytes = 6u * 1024 * 1024;

  RwgpsSync(HttpClient& http, Storage& st, RouteLibrary& lib) : http_(http), st_(st), lib_(lib) {}

  // Background work (blocking; one at a time). Each ends in kDone or kFailed.
  // Downloads pinned routes that are new or changed since the last sync. A route deleted on
  // the unit stays deleted until it changes on Ride with GPS; unpinned routes stay.
  void sync(const std::atomic<bool>* cancel = nullptr);
  // Swaps email and password for a token through the relay and saves rwgps.json.
  void login(const std::string& relay, const std::string& email, const std::string& password);

  // Marks the work as started, so the screen shows it before the background task runs.
  void begin(RwgpsStatus::Stage stage);
  RwgpsStatus status() const;
  bool busy() const { return rwgps_busy(status().stage); }
  // Back to kIdle once a result has been shown.
  void clear_result();
  // Shows a status as if work were running, for screenshots.
  void show(const RwgpsStatus& s);

  // Whether a route file of this many bytes can be read and parsed in the memory free now
  // (the firmware asks its heap; unset: always). Set before any sync.
  void set_fits_in_memory(std::function<bool(std::size_t)> f) { fits_ = std::move(f); }

  // From the UI.
  std::optional<RwgpsAccount> account();
  bool save_account(const RwgpsAccount& a);
  void sign_out();  // forgets the token; synced routes stay
  std::set<std::string> fresh_paths();
  void mark_seen(const std::string& path);
  void forget_path(const std::string& path);  // the rider deleted it: never "New" again

 private:
  void set(const RwgpsStatus& s);
  void fail(const std::string& why);
  HttpRequest request(const RwgpsAccount& a, const std::string& sub, std::size_t max_bytes) const;
  HttpResponse get(const RwgpsAccount& a, const std::string& sub, std::size_t max_bytes);

  HttpClient& http_;
  Storage& st_;
  RouteLibrary& lib_;
  mutable std::mutex mu_;   // status_
  std::mutex files_mu_;      // rwgps_routes.json, between the sync and the screen
  RwgpsStatus status_;
  std::function<bool(std::size_t)> fits_;
};

// "https://x.workers.dev" from what the rider typed: trimmed, https:// added when missing, no
// trailing slash. Empty when it can't be an https address.
std::string normalize_relay(std::string_view typed);

}  // namespace hog
