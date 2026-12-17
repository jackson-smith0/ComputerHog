#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <vector>

#include "core/transfer/phone_link.hpp"
#include "hal/phone_radio.hpp"
#include "platform/host/ws_server.hpp"

namespace hog {

// The phone link's radio as a local WebSocket, so the phone page opened with ?bridge=<url()>
// talks to the simulator as it would to the device over Bluetooth. Each message starts with a
// channel byte:
//   page to sim: 0 = Control write, 1 = Data write
//   sim to page: 0x10 = Control notification, 0x11 = Out notification
// Advertising has no meaning here: the page connects whenever it has the address.
class WsPhoneRadio : public PhoneRadio {
 public:
  // The MTU a phone typically negotiates with the device.
  static constexpr std::uint16_t kMtu = 247;

  bool listen(std::uint16_t port) { return ws_.listen(port); }
  std::uint16_t port() const { return ws_.port(); }
  std::string url() const { return ws_.url(); }
  // Waits up to `timeout_ms` for the page; what happened is kept for poll().
  void serve(int timeout_ms);

  void set_advertising(Advertise) override {}
  void poll(std::vector<PhoneRadioEvent>& out) override;
  void notify(bool out, std::span<const std::uint8_t> bytes) override;
  std::size_t queued() const override { return 0; }  // the socket queues; it never holds back

 private:
  WsServer ws_;
  std::vector<PhoneRadioEvent> events_;
};

// The phone link behind the WebSocket radio.
class PhoneBridge {
 public:
  // `pairing` null: the page needs no pairing (the headless bridge).
  PhoneBridge(Storage& st, RouteLibrary& lib, RideIndex& index, ConfigChecks checks,
              PhonePairing* pairing = nullptr)
      : link_(radio_, st, lib, index, std::move(checks), pairing) {}

  bool listen(std::uint16_t port) { return radio_.listen(port); }
  std::uint16_t port() const { return radio_.port(); }
  // ws://127.0.0.1:PORT/?t=TOKEN: the page needs the token, so other pages cannot connect.
  std::string url() const { return radio_.url(); }
  const PhoneLink& link() const { return link_; }

  using Result = PhoneLink::Result;
  // Serves for up to `timeout_ms`; `now` is the clock pairing runs on.
  Result poll(int timeout_ms, Millis now);

 private:
  WsPhoneRadio radio_;
  PhoneLink link_;
};

}  // namespace hog
