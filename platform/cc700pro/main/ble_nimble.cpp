// SPDX-License-Identifier: GPL-3.0-or-later
// Bike sensors over Bluetooth LE: scanning, one connection attempt at a time, and for each link
// the discovery of the measurement and battery characteristics and switching their
// notifications on. Everything that calls NimBLE runs on its host task.

#include "platform/cc700pro/main/ble_nimble.hpp"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <deque>
#include <optional>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "host/ble_hs.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "platform/cc700pro/main/ble_phone.hpp"

namespace hog::cc700 {
namespace {

const char* const TAG = "ble";

// Events waiting for the main loop at most; adverts beyond it are dropped (the next ones come
// within a second), link events never are.
constexpr std::size_t kMaxQueuedAdverts = 48;
// An address is reported at most this often while scanning, however often it advertises.
constexpr std::int64_t kAdvertEveryUs = 1000000;
constexpr std::size_t kRecentAdverts = 32;
constexpr std::int32_t kConnectTimeoutMs = 10000;
constexpr std::uint16_t kCccdUuid = 0x2902;

// Measurement characteristics first, then the battery level.
constexpr std::uint16_t kWanted[] = {ble_uuid::kHeartRateMeasurement, ble_uuid::kCscMeasurement,
                                     ble_uuid::kCyclingPowerMeasurement, ble_uuid::kBatteryLevel};

struct Chr {
  std::uint16_t uuid = 0;
  std::uint16_t def_handle = 0;
  std::uint16_t val_handle = 0;
  std::uint8_t props = 0;
  std::uint16_t end_handle = 0xFFFF;
  bool subscribed = false;
};

// One link, from the connection to kReady. Touched only on the host task.
struct Link {
  std::uint16_t handle = 0;
  std::vector<std::uint16_t> def_handles;  // of every characteristic, to find where each ends
  std::vector<Chr> chrs;                   // the wanted ones
  std::size_t step = 0;                    // the characteristic being subscribed
  std::uint16_t cccd = 0;                  // found by the descriptor discovery running
  bool ready = false;
};

struct Command {
  enum class Kind { kScan, kStopScan, kConnect, kDisconnect } kind;
  bool active = false;
  BleAddress address;
  int conn = -1;
};

SemaphoreHandle_t g_lock;
std::deque<BleEvent> g_events;  // under g_lock
std::size_t g_queued_adverts = 0;
std::vector<Command> g_commands;  // under g_lock
ble_npl_event g_command_event;
std::atomic<bool> g_synced{false};
std::atomic<bool> g_scanning{false};
bool g_scan_active = false;
BleAddress g_pending;  // the address of the connection attempt running
bool g_cancelled = false;  // the next failed attempt is one we cancelled: not reported
std::uint8_t g_own_addr_type = 0;
std::vector<Link> g_links;
struct Recent {
  ble_addr_t addr;
  std::int64_t at_us;
};
std::vector<Recent> g_recent;

class Lock {
 public:
  Lock() { xSemaphoreTake(g_lock, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(g_lock); }
};

void emit(BleEvent e) {
  Lock l;
  if (e.kind == BleEvent::Kind::kAdvert) {
    if (g_queued_adverts >= kMaxQueuedAdverts) return;
    ++g_queued_adverts;
  }
  g_events.push_back(std::move(e));
}

BleAddress to_address(const ble_addr_t& a) {
  BleAddress out;
  for (int i = 0; i < 6; ++i) out.bytes[static_cast<std::size_t>(i)] = a.val[5 - i];
  out.type = a.type;
  return out;
}

ble_addr_t to_ble_addr(const BleAddress& a) {
  ble_addr_t out{};
  out.type = a.type;
  for (int i = 0; i < 6; ++i) out.val[5 - i] = a.bytes[static_cast<std::size_t>(i)];
  return out;
}

Link* link_of(std::uint16_t handle) {
  for (Link& l : g_links) {
    if (l.handle == handle) return &l;
  }
  return nullptr;
}

int gap_event(ble_gap_event* event, void* arg);
void subscribe_next(Link& link);

void start_disc() {
  ble_gap_disc_params p{};
  // Searching (active, for names): 50 ms of every 100 ms. Reconnecting (passive): 30 ms of every
  // 300 ms, which still hears a sensor advertising every second or so within a few seconds.
  p.itvl = g_scan_active ? 160 : 480;
  p.window = g_scan_active ? 80 : 48;
  p.passive = g_scan_active ? 0 : 1;
  p.filter_duplicates = 0;  // a sensor must be heard again after a failed attempt
  const int rc = ble_gap_disc(g_own_addr_type, BLE_HS_FOREVER, &p, gap_event, nullptr);
  if (rc == 0 || rc == BLE_HS_EALREADY) {
    g_scanning = true;
  } else {
    ESP_LOGW(TAG, "scan did not start: %d", rc);
    g_scanning = false;
  }
}

void stop_disc() {
  if (ble_gap_disc_active()) ble_gap_disc_cancel();
  g_scanning = false;
}

void fail_link(Link& link, const char* why, int rc) {
  ESP_LOGW(TAG, "conn %u: %s (%d), dropping it", link.handle, why, rc);
  ble_gap_terminate(link.handle, BLE_ERR_REM_USER_CONN_TERM);
}

void finish_link(Link& link) {
  link.ready = true;
  BleEvent e;
  e.kind = BleEvent::Kind::kReady;
  e.conn = link.handle;
  for (const Chr& c : link.chrs) {
    if (c.subscribed && c.uuid != ble_uuid::kBatteryLevel) e.services.push_back(c.uuid);
  }
  ESP_LOGI(TAG, "conn %u ready, %u measurement(s)", link.handle,
           static_cast<unsigned>(e.services.size()));
  emit(std::move(e));
}

int on_battery_read(std::uint16_t conn, const ble_gatt_error* error, ble_gatt_attr* attr, void*) {
  Link* link = link_of(conn);
  if (link == nullptr) return 0;
  if (error->status == 0 && attr != nullptr && attr->om != nullptr) {
    BleEvent e;
    e.kind = BleEvent::Kind::kNotify;
    e.conn = conn;
    e.uuid = ble_uuid::kBatteryLevel;
    e.data.resize(OS_MBUF_PKTLEN(attr->om));
    ble_hs_mbuf_to_flat(attr->om, e.data.data(), static_cast<std::uint16_t>(e.data.size()), nullptr);
    emit(std::move(e));
  }
  // A battery level that cannot be read is not worth the link.
  ++link->step;
  subscribe_next(*link);
  return 0;
}

int on_cccd_written(std::uint16_t conn, const ble_gatt_error* error, ble_gatt_attr*, void*) {
  Link* link = link_of(conn);
  if (link == nullptr) return 0;
  Chr& c = link->chrs[link->step];
  if (error->status == 0) {
    c.subscribed = true;
  } else {
    ESP_LOGW(TAG, "conn %u: notifications for 0x%04X refused (%d)", conn, c.uuid, error->status);
  }
  if (c.uuid == ble_uuid::kBatteryLevel) {
    const int rc = ble_gattc_read(conn, c.val_handle, on_battery_read, nullptr);
    if (rc == 0) return 0;
  }
  ++link->step;
  subscribe_next(*link);
  return 0;
}

int on_dsc(std::uint16_t conn, const ble_gatt_error* error, std::uint16_t, const ble_gatt_dsc* dsc,
           void*) {
  Link* link = link_of(conn);
  if (link == nullptr) return 0;
  if (error->status == 0 && dsc != nullptr) {
    if (dsc->uuid.u.type == BLE_UUID_TYPE_16 && ble_uuid_u16(&dsc->uuid.u) == kCccdUuid) {
      link->cccd = dsc->handle;
    }
    return 0;
  }
  Chr& c = link->chrs[link->step];
  if (link->cccd != 0) {
    // Notify where offered, otherwise indicate.
    const std::uint8_t value[2] = {
        static_cast<std::uint8_t>((c.props & BLE_GATT_CHR_PROP_NOTIFY) ? 0x01 : 0x02), 0x00};
    const int rc = ble_gattc_write_flat(conn, link->cccd, value, sizeof value, on_cccd_written, nullptr);
    if (rc == 0) return 0;
    ESP_LOGW(TAG, "conn %u: CCCD write failed to start (%d)", conn, rc);
  }
  ++link->step;
  subscribe_next(*link);
  return 0;
}

void subscribe_next(Link& link) {
  while (link.step < link.chrs.size()) {
    Chr& c = link.chrs[link.step];
    const bool can = (c.props & (BLE_GATT_CHR_PROP_NOTIFY | BLE_GATT_CHR_PROP_INDICATE)) != 0;
    if (can && c.end_handle > c.val_handle) {
      link.cccd = 0;
      const int rc = ble_gattc_disc_all_dscs(link.handle, c.val_handle, c.end_handle, on_dsc, nullptr);
      if (rc == 0) return;
      ESP_LOGW(TAG, "conn %u: descriptor discovery failed to start (%d)", link.handle, rc);
    } else if (c.uuid == ble_uuid::kBatteryLevel) {
      // A battery level without notifications: read it once.
      if (ble_gattc_read(link.handle, c.val_handle, on_battery_read, nullptr) == 0) return;
    }
    ++link.step;
  }
  const bool any = std::any_of(link.chrs.begin(), link.chrs.end(), [](const Chr& c) {
    return c.subscribed && c.uuid != ble_uuid::kBatteryLevel;
  });
  if (!any) {
    fail_link(link, "no measurement to listen to", 0);
    return;
  }
  finish_link(link);
}

int on_chr(std::uint16_t conn, const ble_gatt_error* error, const ble_gatt_chr* chr, void*) {
  Link* link = link_of(conn);
  if (link == nullptr) return 0;
  if (error->status == 0 && chr != nullptr) {
    link->def_handles.push_back(chr->def_handle);
    if (chr->uuid.u.type == BLE_UUID_TYPE_16) {
      const std::uint16_t u = ble_uuid_u16(&chr->uuid.u);
      const bool wanted = std::find(std::begin(kWanted), std::end(kWanted), u) != std::end(kWanted);
      const bool dup = std::any_of(link->chrs.begin(), link->chrs.end(),
                                   [&](const Chr& c) { return c.uuid == u; });
      if (wanted && !dup) {
        Chr c;
        c.uuid = u;
        c.def_handle = chr->def_handle;
        c.val_handle = chr->val_handle;
        c.props = chr->properties;
        link->chrs.push_back(c);
      }
    }
    return 0;
  }
  if (error->status != BLE_HS_EDONE) {
    fail_link(*link, "characteristic discovery failed", error->status);
    return 0;
  }
  // Each characteristic ends just before the next one begins (or a service, which does too).
  std::sort(link->def_handles.begin(), link->def_handles.end());
  for (Chr& c : link->chrs) {
    const auto next = std::upper_bound(link->def_handles.begin(), link->def_handles.end(), c.def_handle);
    c.end_handle = next == link->def_handles.end() ? 0xFFFF : static_cast<std::uint16_t>(*next - 1);
  }
  // Measurements first, then the battery.
  std::stable_sort(link->chrs.begin(), link->chrs.end(), [](const Chr& a, const Chr& b) {
    return (a.uuid == ble_uuid::kBatteryLevel) < (b.uuid == ble_uuid::kBatteryLevel);
  });
  link->step = 0;
  subscribe_next(*link);
  return 0;
}

int gap_event(ble_gap_event* event, void*) {
  switch (event->type) {
    case BLE_GAP_EVENT_DISC: {
      const ble_gap_disc_desc& d = event->disc;
      const std::int64_t now = esp_timer_get_time();
      bool recent = false;
      for (Recent& r : g_recent) {
        if (ble_addr_cmp(&r.addr, &d.addr) == 0) {
          recent = now - r.at_us < kAdvertEveryUs;
          if (!recent) r.at_us = now;
          break;
        }
      }
      ble_hs_adv_fields f{};
      const bool parsed = ble_hs_adv_parse_fields(&f, d.data, d.length_data) == 0;
      const bool has_name = parsed && f.name != nullptr && f.name_len > 0;
      // A scan response with a name always counts: it follows the advert within milliseconds.
      if (recent && !has_name) return 0;
      if (!recent) {
        auto it = std::find_if(g_recent.begin(), g_recent.end(),
                               [&](const Recent& r) { return ble_addr_cmp(&r.addr, &d.addr) == 0; });
        if (it == g_recent.end()) {
          if (g_recent.size() >= kRecentAdverts) g_recent.erase(g_recent.begin());
          Recent r;
          r.addr = d.addr;
          r.at_us = now;
          g_recent.push_back(r);
        }
      }
      BleEvent e;
      e.kind = BleEvent::Kind::kAdvert;
      e.address = to_address(d.addr);
      e.rssi = d.rssi;
      if (parsed) {
        if (has_name) e.name.assign(reinterpret_cast<const char*>(f.name), f.name_len);
        for (int i = 0; i < f.num_uuids16; ++i) e.services.push_back(ble_uuid_u16(&f.uuids16[i].u));
      }
      emit(std::move(e));
      return 0;
    }
    case BLE_GAP_EVENT_DISC_COMPLETE:
      g_scanning = false;
      return 0;
    case BLE_GAP_EVENT_CONNECT: {
      ble_gap_conn_desc desc{};
      if (event->connect.status != 0) {
        if (g_cancelled) {
          g_cancelled = false;
          return 0;
        }
        ESP_LOGI(TAG, "connection attempt failed (%d)", event->connect.status);
        BleEvent e;
        e.kind = BleEvent::Kind::kConnectFailed;
        e.address = g_pending;
        emit(std::move(e));
        return 0;
      }
      const std::uint16_t h = event->connect.conn_handle;
      ble_gap_conn_find(h, &desc);
      Link link;
      link.handle = h;
      g_links.push_back(link);
      BleEvent e;
      e.kind = BleEvent::Kind::kConnected;
      e.address = to_address(desc.peer_id_addr);
      e.conn = h;
      ESP_LOGI(TAG, "connected to %s, conn %u", to_string(e.address).c_str(), h);
      emit(std::move(e));
      const int rc = ble_gattc_disc_all_chrs(h, 1, 0xFFFF, on_chr, nullptr);
      if (rc != 0) fail_link(*link_of(h), "characteristic discovery failed to start", rc);
      return 0;
    }
    case BLE_GAP_EVENT_DISCONNECT: {
      const std::uint16_t h = event->disconnect.conn.conn_handle;
      ESP_LOGI(TAG, "conn %u disconnected (reason 0x%x)", h, event->disconnect.reason);
      g_links.erase(std::remove_if(g_links.begin(), g_links.end(),
                                   [&](const Link& l) { return l.handle == h; }),
                    g_links.end());
      BleEvent e;
      e.kind = BleEvent::Kind::kDisconnected;
      e.conn = h;
      emit(std::move(e));
      return 0;
    }
    case BLE_GAP_EVENT_NOTIFY_RX: {
      Link* link = link_of(event->notify_rx.conn_handle);
      if (link == nullptr) return 0;
      for (const Chr& c : link->chrs) {
        if (c.val_handle != event->notify_rx.attr_handle) continue;
        BleEvent e;
        e.kind = BleEvent::Kind::kNotify;
        e.conn = link->handle;
        e.uuid = c.uuid;
        e.data.resize(OS_MBUF_PKTLEN(event->notify_rx.om));
        ble_hs_mbuf_to_flat(event->notify_rx.om, e.data.data(),
                            static_cast<std::uint16_t>(e.data.size()), nullptr);
        emit(std::move(e));
        break;
      }
      return 0;
    }
    default:
      return 0;
  }
}

void run_commands(ble_npl_event*) {
  std::vector<Command> todo;
  {
    Lock l;
    todo.swap(g_commands);
  }
  if (!g_synced) return;
  for (const Command& c : todo) {
    switch (c.kind) {
      case Command::Kind::kScan:
        if (ble_gap_conn_active()) break;  // the attempt ends first; the manager asks again
        if (ble_gap_disc_active() && g_scan_active == c.active) break;
        stop_disc();
        g_scan_active = c.active;
        start_disc();
        break;
      case Command::Kind::kStopScan:
        stop_disc();
        break;
      case Command::Kind::kConnect: {
        stop_disc();
        if (ble_gap_conn_active() && ble_gap_conn_cancel() == 0) g_cancelled = true;
        g_pending = c.address;
        ble_addr_t addr = to_ble_addr(c.address);
        const int rc = ble_gap_connect(g_own_addr_type, &addr, kConnectTimeoutMs, nullptr,
                                       gap_event, nullptr);
        if (rc != 0) {
          ESP_LOGW(TAG, "connect to %s did not start (%d)", to_string(c.address).c_str(), rc);
          BleEvent e;
          e.kind = BleEvent::Kind::kConnectFailed;
          e.address = c.address;
          emit(std::move(e));
        }
        break;
      }
      case Command::Kind::kDisconnect:
        if (c.conn >= 0) ble_gap_terminate(static_cast<std::uint16_t>(c.conn), BLE_ERR_REM_USER_CONN_TERM);
        break;
    }
  }
}

void queue_command(const Command& c) {
  {
    Lock l;
    g_commands.push_back(c);
  }
  ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &g_command_event);
}

void on_sync() {
  if (ble_hs_id_infer_auto(0, &g_own_addr_type) != 0) g_own_addr_type = BLE_OWN_ADDR_PUBLIC;
  ESP_LOGI(TAG, "radio ready");
  g_synced = true;
  phone_on_sync(g_own_addr_type);
}

void on_reset(int reason) {
  ESP_LOGW(TAG, "host reset (%d)", reason);
  g_synced = false;
  g_scanning = false;
  phone_on_reset();
}

void host_task(void*) {
  nimble_port_run();  // returns only after nimble_port_stop()
  nimble_port_freertos_deinit();
}

}  // namespace

NimbleCentral::NimbleCentral() {
  g_lock = xSemaphoreCreateMutex();
  const esp_err_t err = nimble_port_init();
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Bluetooth did not start: %s", esp_err_to_name(err));
    return;
  }
  ble_hs_cfg.sync_cb = on_sync;
  ble_hs_cfg.reset_cb = on_reset;
  ble_npl_event_init(&g_command_event, run_commands, nullptr);
  phone_gatt_register();  // the phone link's service, before the host starts
  nimble_port_freertos_init(host_task);
  started_ = true;
}

NimbleCentral::~NimbleCentral() {
  if (started_ && nimble_port_stop() == 0) nimble_port_deinit();
}

bool NimbleCentral::ready() const { return started_ && g_synced; }

void NimbleCentral::start_scan(bool active) {
  if (!ready()) return;
  g_scanning = true;  // as asked; the host task corrects it if the scan cannot start
  queue_command({Command::Kind::kScan, active, {}, -1});
}

void NimbleCentral::stop_scan() {
  if (!ready()) return;
  g_scanning = false;
  queue_command({Command::Kind::kStopScan, false, {}, -1});
}

bool NimbleCentral::scanning() const { return g_scanning; }

void NimbleCentral::connect(const BleAddress& a) {
  if (!ready()) return;
  g_scanning = false;
  queue_command({Command::Kind::kConnect, false, a, -1});
}

void NimbleCentral::disconnect(int conn) {
  if (!ready()) return;
  queue_command({Command::Kind::kDisconnect, false, {}, conn});
}

void NimbleCentral::poll(std::vector<BleEvent>& out) {
  Lock l;
  for (BleEvent& e : g_events) out.push_back(std::move(e));
  g_events.clear();
  g_queued_adverts = 0;
}

}  // namespace hog::cc700
