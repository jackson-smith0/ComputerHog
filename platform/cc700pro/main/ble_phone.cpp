// SPDX-License-Identifier: GPL-3.0-or-later
// The phone link (docs/phone-transfer-protocol.md) as a NimBLE GATT server: one phone at a time,
// advertising as the phone link asks while none is connected. Writes are handed to the main
// loop as events; notifications are queued here and sent by the host task, retried when the
// radio is short of buffers. Everything that calls NimBLE runs on the host task.

#include "platform/cc700pro/main/ble_phone.hpp"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <deque>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "host/ble_hs.h"
#include "nimble/nimble_port.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

namespace hog::cc700 {
namespace {

const char* const TAG = "phone";

// The MTU the unit offers; the phone picks the smaller of its own and this.
constexpr std::uint16_t kPreferredMtu = 247;
// Advertising intervals in 0.625 ms units: 100 ms while pairing (found at once), about 1 s
// otherwise (a phone reconnecting finds it within a few seconds, at little battery cost).
constexpr std::uint16_t kFastMin = 160, kFastMax = 176;
constexpr std::uint16_t kSlowMin = 1600, kSlowMax = 1680;
// A notification the radio had no buffer for is tried again after this.
constexpr std::int32_t kRetryMs = 5;

// 6b1e000X-7a3c-4c1e-9d2a-0c0ffee0a1b2, least significant byte first.
#define HOG_UUID(x)                                                                         \
  BLE_UUID128_INIT(0xb2, 0xa1, 0xe0, 0xfe, 0x0f, 0x0c, 0x2a, 0x9d, 0x1e, 0x4c, 0x3c, 0x7a, \
                   (x), 0x00, 0x1e, 0x6b)
const ble_uuid128_t kService = HOG_UUID(0x01);
const ble_uuid128_t kControl = HOG_UUID(0x02);
const ble_uuid128_t kData = HOG_UUID(0x03);
const ble_uuid128_t kOut = HOG_UUID(0x04);

std::uint16_t g_control_handle = 0;
std::uint16_t g_out_handle = 0;

SemaphoreHandle_t g_lock;
std::deque<PhoneRadioEvent> g_events;  // under g_lock
struct Note {
  bool out;
  std::vector<std::uint8_t> bytes;
};
std::deque<Note> g_notes;  // under g_lock
std::atomic<std::size_t> g_queued{0};
std::atomic<PhoneRadio::Advertise> g_want{PhoneRadio::Advertise::kOff};
std::atomic<bool> g_synced{false};
char g_name[24] = "";  // set on the host task before g_synced

// Host task only.
std::uint8_t g_own_addr_type = 0;
int g_conn = -1;  // the phone's connection
PhoneRadio::Advertise g_advertising = PhoneRadio::Advertise::kOff;
ble_npl_event g_apply_event;
ble_npl_event g_send_event;
ble_npl_callout g_retry;

class Lock {
 public:
  Lock() { xSemaphoreTake(g_lock, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(g_lock); }
};

// Events waiting for the main loop at most. Past it (the main loop not taking them, as in USB
// drive mode) the phone is dropped rather than memory filled: its transfer could not go on anyway.
constexpr std::size_t kMaxEvents = 256;

void emit(PhoneRadioEvent e) {
  bool overflow = false;
  {
    Lock l;
    if (g_events.size() < kMaxEvents || e.kind == PhoneRadioEvent::Kind::kDisconnected) {
      g_events.push_back(std::move(e));
    } else {
      overflow = true;
    }
  }
  if (overflow && g_conn >= 0) {
    ESP_LOGW(TAG, "phone events not taken: dropping the phone");
    ble_gap_terminate(static_cast<std::uint16_t>(g_conn), BLE_ERR_REM_USER_CONN_TERM);
  }
}

void drop_notes() {
  Lock l;
  g_notes.clear();
  g_queued = 0;
}

int on_access(std::uint16_t conn, std::uint16_t attr, ble_gatt_access_ctxt* ctxt, void*) {
  if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) return BLE_ATT_ERR_UNLIKELY;
  if (static_cast<int>(conn) != g_conn) return BLE_ATT_ERR_UNLIKELY;
  PhoneRadioEvent e;
  e.kind = attr == g_control_handle ? PhoneRadioEvent::Kind::kControl : PhoneRadioEvent::Kind::kData;
  const std::uint16_t len = OS_MBUF_PKTLEN(ctxt->om);
  e.data.resize(len);
  if (ble_hs_mbuf_to_flat(ctxt->om, e.data.data(), len, nullptr) != 0) return BLE_ATT_ERR_UNLIKELY;
  emit(std::move(e));
  return 0;
}

const ble_gatt_chr_def kChrs[] = {
    {.uuid = &kControl.u,
     .access_cb = on_access,
     .arg = nullptr,
     .descriptors = nullptr,
     .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_NOTIFY,
     .min_key_size = 0,
     .val_handle = &g_control_handle,
     .cpfd = nullptr},
    {.uuid = &kData.u,
     .access_cb = on_access,
     .arg = nullptr,
     .descriptors = nullptr,
     .flags = BLE_GATT_CHR_F_WRITE_NO_RSP | BLE_GATT_CHR_F_WRITE,
     .min_key_size = 0,
     .val_handle = nullptr,
     .cpfd = nullptr},
    {.uuid = &kOut.u,
     .access_cb = on_access,
     .arg = nullptr,
     .descriptors = nullptr,
     .flags = BLE_GATT_CHR_F_NOTIFY,
     .min_key_size = 0,
     .val_handle = &g_out_handle,
     .cpfd = nullptr},
    {},
};

const ble_gatt_svc_def kServices[] = {
    {.type = BLE_GATT_SVC_TYPE_PRIMARY, .uuid = &kService.u, .includes = nullptr, .characteristics = kChrs},
    {},
};

int gap_event(ble_gap_event* event, void*);

void stop_adv() {
  if (ble_gap_adv_active()) ble_gap_adv_stop();
  g_advertising = PhoneRadio::Advertise::kOff;
}

// Advertises as asked, unless a phone is connected.
void apply(ble_npl_event* = nullptr) {
  if (!g_synced) return;
  const PhoneRadio::Advertise want = g_conn >= 0 ? PhoneRadio::Advertise::kOff : g_want.load();
  if (want == g_advertising && (want == PhoneRadio::Advertise::kOff || ble_gap_adv_active())) return;
  stop_adv();
  if (want == PhoneRadio::Advertise::kOff) return;

  ble_hs_adv_fields adv{};
  adv.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
  adv.uuids128 = &kService;
  adv.num_uuids128 = 1;
  adv.uuids128_is_complete = 1;
  int rc = ble_gap_adv_set_fields(&adv);
  ble_hs_adv_fields rsp{};
  rsp.name = reinterpret_cast<const std::uint8_t*>(g_name);
  rsp.name_len = static_cast<std::uint8_t>(std::strlen(g_name));
  rsp.name_is_complete = 1;
  if (rc == 0) rc = ble_gap_adv_rsp_set_fields(&rsp);
  ble_gap_adv_params p{};
  p.conn_mode = BLE_GAP_CONN_MODE_UND;
  p.disc_mode = BLE_GAP_DISC_MODE_GEN;
  const bool fast = want == PhoneRadio::Advertise::kFast;
  p.itvl_min = fast ? kFastMin : kSlowMin;
  p.itvl_max = fast ? kFastMax : kSlowMax;
  if (rc == 0) rc = ble_gap_adv_start(g_own_addr_type, nullptr, BLE_HS_FOREVER, &p, gap_event, nullptr);
  if (rc != 0) {
    ESP_LOGW(TAG, "advertising did not start: %d", rc);
    return;
  }
  g_advertising = want;
  ESP_LOGI(TAG, "advertising as %s (%s)", g_name, fast ? "fast" : "slow");
}

// Sends queued notifications until the radio runs out of buffers (then the retry timer carries
// on). NimBLE reports BLE_GAP_EVENT_NOTIFY_TX from inside ble_gatts_notify_custom(), so nothing
// here may be started from that event: the guard keeps a call from running inside another.
void send_notes(ble_npl_event* = nullptr) {
  static bool sending = false;
  if (sending) return;
  sending = true;
  struct Done {
    ~Done() { sending = false; }
  } done;
  for (;;) {
    Note n;
    {
      Lock l;
      if (g_notes.empty()) return;
      n = g_notes.front();
    }
    if (g_conn < 0) {
      drop_notes();
      return;
    }
    os_mbuf* om = ble_hs_mbuf_from_flat(n.bytes.data(), static_cast<std::uint16_t>(n.bytes.size()));
    int rc = om == nullptr ? BLE_HS_ENOMEM
                           : ble_gatts_notify_custom(static_cast<std::uint16_t>(g_conn),
                                                     n.out ? g_out_handle : g_control_handle, om);
    if (rc == BLE_HS_ENOMEM || rc == BLE_HS_EBUSY) {
      ble_npl_callout_reset(&g_retry, ble_npl_time_ms_to_ticks32(kRetryMs));
      return;
    }
    if (rc != 0) ESP_LOGW(TAG, "notification not sent: %d", rc);
    Lock l;
    if (!g_notes.empty()) g_notes.pop_front();
    g_queued = g_notes.size();
  }
}

int gap_event(ble_gap_event* event, void*) {
  switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
      g_advertising = PhoneRadio::Advertise::kOff;  // advertising ends with a connection
      if (event->connect.status != 0) {
        apply();
        return 0;
      }
      g_conn = event->connect.conn_handle;
      {
        PhoneRadioEvent e;
        e.kind = PhoneRadioEvent::Kind::kConnected;
        e.mtu = ble_att_mtu(event->connect.conn_handle);
        emit(std::move(e));
      }
      ESP_LOGI(TAG, "phone connected, conn %d", g_conn);
      return 0;
    case BLE_GAP_EVENT_DISCONNECT:
      if (event->disconnect.conn.conn_handle != g_conn) return 0;
      ESP_LOGI(TAG, "phone disconnected (reason 0x%x)", event->disconnect.reason);
      g_conn = -1;
      drop_notes();
      {
        PhoneRadioEvent e;
        e.kind = PhoneRadioEvent::Kind::kDisconnected;
        emit(std::move(e));
      }
      apply();
      return 0;
    case BLE_GAP_EVENT_MTU:
      if (event->mtu.conn_handle == g_conn) {
        PhoneRadioEvent e;
        e.kind = PhoneRadioEvent::Kind::kMtu;
        e.mtu = event->mtu.value;
        emit(std::move(e));
      }
      return 0;
    case BLE_GAP_EVENT_ADV_COMPLETE:
      g_advertising = PhoneRadio::Advertise::kOff;
      apply();
      return 0;
    default:
      return 0;
  }
}

}  // namespace

void phone_gatt_register() {
  g_lock = xSemaphoreCreateMutex();
  ble_svc_gap_init();
  ble_svc_gatt_init();
  int rc = ble_gatts_count_cfg(kServices);
  if (rc == 0) rc = ble_gatts_add_svcs(kServices);
  if (rc != 0) ESP_LOGE(TAG, "phone service not registered: %d", rc);
  ble_att_set_preferred_mtu(kPreferredMtu);
  ble_npl_event_init(&g_apply_event, apply, nullptr);
  ble_npl_event_init(&g_send_event, send_notes, nullptr);
  ble_npl_callout_init(&g_retry, nimble_port_get_dflt_eventq(), send_notes, nullptr);
}

void phone_on_sync(std::uint8_t own_addr_type) {
  g_own_addr_type = own_addr_type;
  std::uint8_t addr[6] = {};
  ble_hs_id_copy_addr(own_addr_type == BLE_OWN_ADDR_PUBLIC ? BLE_ADDR_PUBLIC : BLE_ADDR_RANDOM, addr, nullptr);
  std::snprintf(g_name, sizeof g_name, "ComputerHog %02X%02X", addr[1], addr[0]);
  ble_svc_gap_device_name_set(g_name);
  g_advertising = PhoneRadio::Advertise::kOff;
  g_synced = true;
  apply();
}

void phone_on_reset() {
  g_synced = false;
  g_advertising = PhoneRadio::Advertise::kOff;
  if (g_conn >= 0) {
    g_conn = -1;
    drop_notes();
    PhoneRadioEvent e;
    e.kind = PhoneRadioEvent::Kind::kDisconnected;
    emit(std::move(e));
  }
}

NimblePhoneRadio::NimblePhoneRadio() = default;

void NimblePhoneRadio::set_advertising(Advertise mode) {
  g_want = mode;
  ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &g_apply_event);
}

void NimblePhoneRadio::poll(std::vector<PhoneRadioEvent>& out) {
  Lock l;
  for (PhoneRadioEvent& e : g_events) out.push_back(std::move(e));
  g_events.clear();
}

void NimblePhoneRadio::notify(bool out, std::span<const std::uint8_t> bytes) {
  {
    Lock l;
    g_notes.push_back({out, std::vector<std::uint8_t>(bytes.begin(), bytes.end())});
    g_queued = g_notes.size();
  }
  ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &g_send_event);
}

std::size_t NimblePhoneRadio::queued() const { return g_queued; }

std::string NimblePhoneRadio::name() const { return g_synced ? std::string(g_name) : std::string(); }

}  // namespace hog::cc700
