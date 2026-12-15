#include "core/sensors/sensor_manager.hpp"

#include <cJSON.h>

#include <algorithm>
#include <cstdio>
#include <memory>

namespace hog {
namespace {

struct JsonDeleter {
  void operator()(cJSON* j) const { cJSON_Delete(j); }
};
using Json = std::unique_ptr<cJSON, JsonDeleter>;

constexpr std::size_t kMaxHeard = 64;
constexpr std::size_t kMaxNameLen = 30;
// The scan is asked for again at most this often when the radio stopped it by itself.
constexpr Millis kScanRetryMs = 1000;

const char* kind_key(SensorKind k) {
  switch (k) {
    case SensorKind::kHeartRate: return "heart_rate";
    case SensorKind::kPower: return "power";
    case SensorKind::kSpeedCadence: return "speed_cadence";
  }
  return "heart_rate";
}

std::optional<SensorKind> kind_from_key(const char* s) {
  for (SensorKind k : {SensorKind::kHeartRate, SensorKind::kPower, SensorKind::kSpeedCadence}) {
    if (std::string_view(s) == kind_key(k)) return k;
  }
  return std::nullopt;
}

bool has(const std::vector<std::uint16_t>& v, std::uint16_t x) {
  return std::find(v.begin(), v.end(), x) != v.end();
}

// Only one heart rate strap or power meter is used at a time; speed and cadence may be two
// sensors (one on the wheel, one on the crank).
bool single_kind(SensorKind k) { return k != SensorKind::kSpeedCadence; }

std::string clean_name(const std::string& name, const BleAddress& a) {
  std::string out;
  for (char c : name) {
    if (out.size() >= kMaxNameLen) break;
    // Printable ASCII only: the screen font has nothing else, and a name is shown as is.
    if (c >= 0x20 && c < 0x7F) out += c;
  }
  while (!out.empty() && out.back() == ' ') out.pop_back();
  if (!out.empty()) return out;
  char buf[24];
  std::snprintf(buf, sizeof buf, "Sensor %02X%02X", a.bytes[4], a.bytes[5]);
  return buf;
}

}  // namespace

const char* sensor_kind_name(SensorKind k) {
  switch (k) {
    case SensorKind::kHeartRate: return "Heart rate";
    case SensorKind::kPower: return "Power";
    case SensorKind::kSpeedCadence: return "Speed/cadence";
  }
  return "";
}

std::optional<SensorKind> sensor_kind_from_services(const std::vector<std::uint16_t>& services) {
  if (has(services, ble_uuid::kCyclingPowerService)) return SensorKind::kPower;
  if (has(services, ble_uuid::kCyclingSpeedCadenceService)) return SensorKind::kSpeedCadence;
  if (has(services, ble_uuid::kHeartRateService)) return SensorKind::kHeartRate;
  return std::nullopt;
}

SensorsLoad parse_sensors_json(std::string_view json) {
  SensorsLoad load;
  if (json.find_first_not_of(" \t\r\n") == std::string_view::npos) return load;
  Json root{cJSON_ParseWithLength(json.data(), json.size())};
  if (!root || !cJSON_IsObject(root.get())) {
    load.errors.push_back("not valid JSON: no sensors loaded");
    return load;
  }
  const cJSON* version = cJSON_GetObjectItemCaseSensitive(root.get(), "version");
  if (!cJSON_IsNumber(version) || version->valuedouble != 1) {
    load.errors.push_back("version: expected 1: no sensors loaded");
    return load;
  }
  const cJSON* list = cJSON_GetObjectItemCaseSensitive(root.get(), "sensors");
  if (!cJSON_IsArray(list)) {
    load.errors.push_back("sensors: expected a list");
    return load;
  }
  int i = 0;
  const cJSON* item = nullptr;
  cJSON_ArrayForEach(item, list) {
    const std::string where = "sensors[" + std::to_string(i++) + "]: ";
    const cJSON* name = cJSON_GetObjectItemCaseSensitive(item, "name");
    const cJSON* address = cJSON_GetObjectItemCaseSensitive(item, "address");
    const cJSON* random = cJSON_GetObjectItemCaseSensitive(item, "random");
    const cJSON* kind = cJSON_GetObjectItemCaseSensitive(item, "kind");
    PairedSensor s;
    if (!cJSON_IsString(address) ||
        !parse_ble_address(address->valuestring, cJSON_IsTrue(random) ? 1 : 0, s.address)) {
      load.errors.push_back(where + "address: expected text like C4:7C:8D:6A:3F:21, skipped");
      continue;
    }
    const std::optional<SensorKind> k = cJSON_IsString(kind) ? kind_from_key(kind->valuestring)
                                                             : std::nullopt;
    if (!k) {
      load.errors.push_back(where + "kind: expected heart_rate, power or speed_cadence, skipped");
      continue;
    }
    s.kind = *k;
    s.name = clean_name(cJSON_IsString(name) ? name->valuestring : "", s.address);
    const bool dup = std::any_of(load.sensors.begin(), load.sensors.end(),
                                 [&](const PairedSensor& p) { return p.address == s.address; });
    if (dup) {
      load.errors.push_back(where + "the same sensor again, skipped");
      continue;
    }
    const auto speed_cadence = std::count_if(load.sensors.begin(), load.sensors.end(), [](const PairedSensor& p) {
      return p.kind == SensorKind::kSpeedCadence;
    });
    if (s.kind == SensorKind::kSpeedCadence &&
        static_cast<std::size_t>(speed_cadence) >= SensorManager::kMaxSpeedCadence) {
      load.errors.push_back(where + "more than " + std::to_string(SensorManager::kMaxSpeedCadence) +
                            " speed/cadence sensors, skipped");
      continue;
    }
    const bool taken = single_kind(s.kind) &&
                       std::any_of(load.sensors.begin(), load.sensors.end(),
                                   [&](const PairedSensor& p) { return p.kind == s.kind; });
    if (taken) {
      load.errors.push_back(where + "a second " + sensor_kind_name(s.kind) + " sensor, skipped");
      continue;
    }
    if (load.sensors.size() >= SensorManager::kMaxPaired) {
      load.errors.push_back(where + "more than " + std::to_string(SensorManager::kMaxPaired) +
                            " sensors, skipped");
      continue;
    }
    load.sensors.push_back(std::move(s));
  }
  return load;
}

std::string write_sensors_json(const std::vector<PairedSensor>& sensors) {
  Json root{cJSON_CreateObject()};
  cJSON_AddNumberToObject(root.get(), "version", 1);
  cJSON* list = cJSON_AddArrayToObject(root.get(), "sensors");
  for (const PairedSensor& s : sensors) {
    cJSON* o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "name", s.name.c_str());
    cJSON_AddStringToObject(o, "address", to_string(s.address).c_str());
    cJSON_AddBoolToObject(o, "random", s.address.type != 0);
    cJSON_AddStringToObject(o, "kind", kind_key(s.kind));
    cJSON_AddItemToArray(list, o);
  }
  char* text = cJSON_Print(root.get());
  std::string out = text ? text : "";
  cJSON_free(text);
  return out + "\n";
}

SensorManager::SensorManager(BleCentral& central, Storage* storage, RideEngine& engine)
    : central_(central), storage_(storage), engine_(engine) {}

std::vector<std::string> SensorManager::load() {
  if (storage_ == nullptr) return {};
  const auto bytes = storage_->read(kFile);
  if (!bytes) return {};
  SensorsLoad l = parse_sensors_json(std::string_view(reinterpret_cast<const char*>(bytes->data()),
                                                      bytes->size()));
  for (Link& old : links_) {
    if (old.conn >= 0) central_.disconnect(old.conn);
  }
  links_.clear();
  for (PairedSensor& s : l.sensors) links_.push_back(make_link(std::move(s)));
  changed();
  return std::move(l.errors);
}

void SensorManager::save() {
  if (storage_ == nullptr) return;
  std::vector<PairedSensor> list;
  for (const Link& l : links_) list.push_back(l.sensor);
  const std::string text = write_sensors_json(list);
  storage_->write_atomic(kFile, std::span(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
}

void SensorManager::poll(Millis now) {
  events_.clear();
  central_.poll(events_);
  for (const BleEvent& e : events_) handle(e, now);
  // An attempt that never finished: give it up so others get their turn.
  for (Link& l : links_) {
    if (l.state == LinkState::kConnecting && now - l.attempt_at >= kConnectTimeoutMs) {
      if (l.conn >= 0) central_.disconnect(l.conn);
      drop_link(l, now);
    }
  }
  run_radio(now);
}

void SensorManager::handle(const BleEvent& e, Millis now) {
  using K = BleEvent::Kind;
  switch (e.kind) {
    case K::kAdvert:
      on_advert(e, now);
      break;
    case K::kConnected:
      if (Link* l = by_address(e.address); l != nullptr && l->state == LinkState::kConnecting) {
        l->conn = e.conn;
      } else {
        central_.disconnect(e.conn);  // forgotten while connecting
      }
      break;
    case K::kReady:
      if (Link* l = by_conn(e.conn)) {
        l->state = LinkState::kConnected;
        l->failures = 0;
        changed();
      }
      break;
    case K::kConnectFailed:
      if (Link* l = by_address(e.address); l != nullptr && l->state == LinkState::kConnecting) {
        drop_link(*l, now);
      }
      break;
    case K::kDisconnected:
      if (Link* l = by_conn(e.conn)) drop_link(*l, now);
      break;
    case K::kNotify:
      if (Link* l = by_conn(e.conn)) on_notify(*l, e, now);
      break;
  }
}

void SensorManager::on_advert(const BleEvent& e, Millis now) {
  if (Link* l = by_address(e.address)) {
    // A paired sensor is around: connect, one attempt at a time.
    if (l->state == LinkState::kSearching && now >= l->retry_after && !attempt_running()) {
      l->state = LinkState::kConnecting;
      l->attempt_at = now;
      l->conn = -1;
      changed();
      central_.connect(l->sensor.address);
      last_scan_cmd_ = now - kScanRetryMs;  // the attempt ends the scan: start again after it
    }
    return;
  }
  if (!searching_) return;
  // Names and services often come in separate packets (advert and scan response): merge them.
  auto it = std::find_if(heard_.begin(), heard_.end(),
                         [&](const Heard& h) { return h.address == e.address; });
  if (it == heard_.end()) {
    if (heard_.size() >= kMaxHeard) heard_.erase(heard_.begin());
    heard_.push_back(Heard{e.address, {}, {}, e.rssi});
    it = heard_.end() - 1;
  }
  if (!e.name.empty()) it->name = e.name;
  for (std::uint16_t s : e.services) {
    if (!has(it->services, s)) it->services.push_back(s);
  }
  it->rssi = e.rssi;
  update_found(*it);
}

void SensorManager::update_found(const Heard& h) {
  const std::optional<SensorKind> kind = sensor_kind_from_services(h.services);
  if (!kind) return;
  const std::string name = clean_name(h.name, h.address);
  auto it = std::find_if(found_.begin(), found_.end(),
                         [&](const FoundSensor& f) { return f.address == h.address; });
  if (it == found_.end()) {
    if (found_.size() >= kMaxFound) return;
    found_.push_back(FoundSensor{h.address, name, *kind, h.rssi});
    changed();
    return;
  }
  // The signal strength alone changes often; it is kept, but redraws only follow names.
  it->rssi = h.rssi;
  if (it->name != name || it->kind != *kind) {
    it->name = name;
    it->kind = *kind;
    changed();
  }
}

void SensorManager::on_notify(Link& l, const BleEvent& e, Millis now) {
  const std::span<const std::uint8_t> data(e.data);
  switch (e.uuid) {
    case ble_uuid::kBatteryLevel:
      if (const auto pct = parse_battery_level(data); pct && pct != l.battery_pct) {
        l.battery_pct = pct;
        changed();
      }
      break;
    case ble_uuid::kHeartRateMeasurement:
      if (const auto hr = parse_heart_rate(data); hr && hr->contact != false) {
        engine_.on_heart_rate({now, hr->bpm});
      }
      break;
    case ble_uuid::kCyclingPowerMeasurement:
      if (const auto p = l.power.feed(data, now)) {
        engine_.on_power({now, p->watts, p->cadence_rpm});
      }
      break;
    case ble_uuid::kCscMeasurement:
      if (const auto c = l.csc.feed(data, now, engine_.profile().wheel_circumference_m)) {
        if (c->speed_mps && accept(wheel_source_, l.sensor.address, now)) {
          engine_.on_speed({now, *c->speed_mps, c->distance_delta_m});
        }
        if (c->cadence_rpm && accept(crank_source_, l.sensor.address, now)) {
          engine_.on_cadence({now, *c->cadence_rpm});
        }
      }
      break;
    default:
      break;
  }
}

bool SensorManager::accept(Source& src, const BleAddress& from, Millis now) {
  if (src.address && *src.address != from && now - src.last <= kSourceStaleMs) return false;
  src.address = from;
  src.last = now;
  return true;
}

void SensorManager::drop_link(Link& l, Millis now) {
  const bool was_up = l.state == LinkState::kConnected;
  l.state = LinkState::kSearching;
  l.conn = -1;
  // A link that worked and dropped is tried again soon; repeated failures wait longer.
  l.failures = was_up ? 0 : l.failures + 1;
  Millis wait = kRetryDelayMs;
  for (int i = 1; i < l.failures && wait < kMaxRetryDelayMs; ++i) wait *= 2;
  l.retry_after = now + std::min(wait, kMaxRetryDelayMs);
  if (wheel_source_.address == l.sensor.address) wheel_source_ = {};
  if (crank_source_.address == l.sensor.address) crank_source_ = {};
  // Fresh decoders: the counters must prime again rather than count the gap as one interval.
  l.csc = CscDecoder{};
  l.power = PowerDecoder{};
  changed();
}

void SensorManager::run_radio(Millis now) {
  if (!central_.ready()) return;
  const bool missing = std::any_of(links_.begin(), links_.end(),
                                   [](const Link& l) { return l.state == LinkState::kSearching; });
  const bool want = (searching_ || missing) && !attempt_running();
  if (!want) {
    if (central_.scanning()) central_.stop_scan();
    return;
  }
  // Names come in scan responses, which only an active scan asks for: active while searching.
  const bool active = searching_;
  if (central_.scanning() && scan_active_ == active) return;
  if (now - last_scan_cmd_ < kScanRetryMs && scan_active_ == active) return;
  if (central_.scanning()) central_.stop_scan();
  central_.start_scan(active);
  scan_active_ = active;
  last_scan_cmd_ = now;
}

void SensorManager::start_search() {
  if (searching_) return;
  searching_ = true;
  heard_.clear();
  found_.clear();
  changed();
}

void SensorManager::stop_search() {
  if (!searching_) return;
  searching_ = false;
  heard_.clear();
  found_.clear();
  changed();
}

bool SensorManager::pair(const BleAddress& address) {
  auto it = std::find_if(found_.begin(), found_.end(),
                         [&](const FoundSensor& f) { return f.address == address; });
  if (it == found_.end()) return false;
  const FoundSensor f = *it;
  if (!can_pair(f.kind)) return false;
  if (single_kind(f.kind)) {
    for (std::size_t i = 0; i < links_.size(); ++i) {
      if (links_[i].sensor.kind == f.kind) {
        forget(i);
        break;
      }
    }
  }
  if (links_.size() >= kMaxPaired) return false;
  links_.push_back(make_link(PairedSensor{f.name, f.address, f.kind}));
  found_.erase(std::find_if(found_.begin(), found_.end(),
                            [&](const FoundSensor& x) { return x.address == address; }));
  save();
  changed();
  return true;
}

void SensorManager::forget(std::size_t index) {
  if (index >= links_.size()) return;
  if (links_[index].conn >= 0) central_.disconnect(links_[index].conn);
  links_.erase(links_.begin() + static_cast<std::ptrdiff_t>(index));
  save();
  changed();
}

std::vector<SensorStatus> SensorManager::status() const {
  std::vector<SensorStatus> out;
  for (const Link& l : links_) out.push_back(SensorStatus{l.sensor, l.state, l.battery_pct});
  return out;
}

std::size_t SensorManager::connected_count() const {
  return static_cast<std::size_t>(std::count_if(
      links_.begin(), links_.end(), [](const Link& l) { return l.state == LinkState::kConnected; }));
}

SensorManager::Link* SensorManager::by_conn(int conn) {
  for (Link& l : links_) {
    if (conn >= 0 && l.conn == conn) return &l;
  }
  return nullptr;
}

SensorManager::Link* SensorManager::by_address(const BleAddress& a) {
  for (Link& l : links_) {
    if (l.sensor.address == a) return &l;
  }
  return nullptr;
}

bool SensorManager::can_pair(SensorKind kind) const {
  if (single_kind(kind)) return true;  // replaces the paired one
  const auto n = std::count_if(links_.begin(), links_.end(),
                               [](const Link& l) { return l.sensor.kind == SensorKind::kSpeedCadence; });
  return static_cast<std::size_t>(n) < kMaxSpeedCadence && links_.size() < kMaxPaired;
}

SensorManager::Link SensorManager::make_link(PairedSensor s) {
  Link l;
  l.sensor = std::move(s);
  return l;
}

bool SensorManager::attempt_running() const {
  return std::any_of(links_.begin(), links_.end(),
                     [](const Link& l) { return l.state == LinkState::kConnecting; });
}

}  // namespace hog
