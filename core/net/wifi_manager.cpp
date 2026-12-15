#include "core/net/wifi_manager.hpp"

#include <cJSON.h>

#include <algorithm>
#include <memory>

namespace hog {
namespace {

struct JsonDeleter {
  void operator()(cJSON* j) const { cJSON_Delete(j); }
};
using Json = std::unique_ptr<cJSON, JsonDeleter>;

// 802.11 limits: names up to 32 bytes, WPA passwords 8 to 63 (or none for an open network).
bool valid(const SavedNetwork& n) {
  return !n.ssid.empty() && n.ssid.size() <= 32 && n.password.size() <= 64;
}

}  // namespace

std::vector<SavedNetwork> parse_wifi_json(std::string_view json) {
  std::vector<SavedNetwork> out;
  const Json root(cJSON_ParseWithLength(json.data(), json.size()));
  if (!root) return out;
  const cJSON* list = cJSON_GetObjectItemCaseSensitive(root.get(), "networks");
  const cJSON* item = nullptr;
  cJSON_ArrayForEach(item, list) {
    const cJSON* ssid = cJSON_GetObjectItemCaseSensitive(item, "ssid");
    const cJSON* password = cJSON_GetObjectItemCaseSensitive(item, "password");
    if (!cJSON_IsString(ssid) || !cJSON_IsString(password)) continue;
    SavedNetwork n{ssid->valuestring, password->valuestring};
    if (valid(n) && out.size() < WifiManager::kMaxSaved) out.push_back(std::move(n));
  }
  return out;
}

std::string write_wifi_json(const std::vector<SavedNetwork>& networks) {
  const Json root(cJSON_CreateObject());
  cJSON_AddNumberToObject(root.get(), "version", 1);
  cJSON* list = cJSON_AddArrayToObject(root.get(), "networks");
  for (const SavedNetwork& n : networks) {
    cJSON* item = cJSON_CreateObject();
    cJSON_AddStringToObject(item, "ssid", n.ssid.c_str());
    cJSON_AddStringToObject(item, "password", n.password.c_str());
    cJSON_AddItemToArray(list, item);
  }
  char* text = cJSON_Print(root.get());
  std::string out = text != nullptr ? text : "";
  cJSON_free(text);
  return out + "\n";
}

WifiManager::WifiManager(WifiRadio& radio, Storage* storage) : radio_(radio), storage_(storage) {
  if (storage_ == nullptr) return;
  if (const auto bytes = storage_->read(kFile)) {
    saved_ = parse_wifi_json(std::string_view(reinterpret_cast<const char*>(bytes->data()), bytes->size()));
  }
}

void WifiManager::open() {
  if (open_) return;
  open_ = true;
  auto_joined_ = false;
  radio_.set_power(true);
  rescan();
}

void WifiManager::close() {
  if (!open_) return;
  open_ = false;
  scanning_ = false;
  pending_ = false;
  radio_.set_power(false);
  last_state_ = WifiLinkState::kOff;
  last_ssid_.clear();
}

void WifiManager::rescan() {
  if (!open_) return;
  scanning_ = true;
  radio_.start_scan();
}

void WifiManager::start_join(const std::string& ssid, const std::string& password) {
  if (!open_) return;
  pending_ = true;
  pending_ssid_ = ssid;
  pending_password_ = password;
  failed_ssid_.clear();
  failure_ = WifiFailure::kNone;
  radio_.connect(ssid, password);
}

void WifiManager::join(const std::string& ssid, const std::string& password) { start_join(ssid, password); }

void WifiManager::join_saved(const std::string& ssid) {
  const auto it = std::find_if(saved_.begin(), saved_.end(), [&](const SavedNetwork& n) { return n.ssid == ssid; });
  start_join(ssid, it != saved_.end() ? it->password : std::string());
}

void WifiManager::forget(const std::string& ssid) {
  const auto it = std::remove_if(saved_.begin(), saved_.end(), [&](const SavedNetwork& n) { return n.ssid == ssid; });
  if (it == saved_.end()) return;
  saved_.erase(it, saved_.end());
  save();
  const WifiLink l = radio_.link();
  if (l.ssid == ssid && (l.state == WifiLinkState::kConnected || l.state == WifiLinkState::kConnecting)) {
    radio_.disconnect();
  }
  if (pending_ssid_ == ssid) pending_ = false;
  sort_networks();
}

bool WifiManager::is_saved(std::string_view ssid) const {
  return std::any_of(saved_.begin(), saved_.end(), [&](const SavedNetwork& n) { return n.ssid == ssid; });
}

void WifiManager::remember(const std::string& ssid, const std::string& password) {
  const SavedNetwork n{ssid, password};
  if (!valid(n)) return;
  const auto it = std::find_if(saved_.begin(), saved_.end(), [&](const SavedNetwork& s) { return s.ssid == ssid; });
  if (it != saved_.end()) {
    if (it == saved_.begin() && it->password == password) return;
    saved_.erase(it);
  }
  saved_.insert(saved_.begin(), n);  // most recently joined first
  if (saved_.size() > kMaxSaved) saved_.resize(kMaxSaved);
  save();
}

void WifiManager::save() {
  if (storage_ == nullptr) return;
  const std::string text = write_wifi_json(saved_);
  storage_->write_atomic(kFile, std::vector<std::uint8_t>(text.begin(), text.end()));
}

void WifiManager::sort_networks() {
  const WifiLink l = radio_.link();
  auto rank = [&](const WifiAp& a) {
    if (l.state == WifiLinkState::kConnected && a.ssid == l.ssid) return 0;
    return is_saved(a.ssid) ? 1 : 2;
  };
  std::stable_sort(networks_.begin(), networks_.end(), [&](const WifiAp& a, const WifiAp& b) {
    const int ra = rank(a), rb = rank(b);
    return ra != rb ? ra < rb : a.rssi > b.rssi;
  });
}

bool WifiManager::poll() {
  if (!open_) return false;
  bool changed = false;
  if (auto found = radio_.take_scan()) {
    scanning_ = false;
    changed = true;
    networks_.clear();
    for (WifiAp& ap : *found) {
      if (ap.ssid.empty()) continue;  // hidden networks have no name to show
      const auto same = std::find_if(networks_.begin(), networks_.end(), [&](const WifiAp& n) { return n.ssid == ap.ssid; });
      if (same == networks_.end()) {
        networks_.push_back(std::move(ap));
      } else if (ap.rssi > same->rssi) {
        *same = std::move(ap);
      }
    }
    sort_networks();
    const WifiLinkState st = radio_.link().state;
    const bool idle = st != WifiLinkState::kConnected && st != WifiLinkState::kConnecting;
    if (!auto_joined_ && idle && !pending_) {
      // saved_ is most recently joined first; join the strongest of those in range.
      const WifiAp* best = nullptr;
      for (const WifiAp& ap : networks_) {
        if (is_saved(ap.ssid) && (best == nullptr || ap.rssi > best->rssi)) best = &ap;
      }
      if (best != nullptr) {
        auto_joined_ = true;
        join_saved(best->ssid);
      }
    }
  }
  const WifiLink l = radio_.link();
  if (l.state != last_state_ || l.ssid != last_ssid_) {
    last_state_ = l.state;
    last_ssid_ = l.ssid;
    changed = true;
    sort_networks();
  }
  // Settled on the network being joined (the radio reports connecting as soon as asked).
  if (pending_ && l.ssid == pending_ssid_) {
    if (l.state == WifiLinkState::kConnected) {
      pending_ = false;
      changed = true;
      remember(pending_ssid_, pending_password_);
      sort_networks();
    } else if (l.state == WifiLinkState::kFailed) {
      pending_ = false;
      changed = true;
      failed_ssid_ = pending_ssid_;
      failure_ = l.failure;
    }
  }
  return changed;
}

}  // namespace hog
