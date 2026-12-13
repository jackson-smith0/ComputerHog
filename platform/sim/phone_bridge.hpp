#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "core/transfer/transfer_service.hpp"
#include "platform/host/ws_server.hpp"

namespace hog {

// Puts the device's phone service (TransferService) behind a local WebSocket, so the phone page
// opened with ?bridge=<url()> talks to the simulator as it would to the device over
// Bluetooth. Each message starts with a channel byte:
//   page to sim: 0 = Control write, 1 = Data write
//   sim to page: 0x10 = Control notification, 0x11 = Out notification
class PhoneBridge {
 public:
  // The MTU a phone typically negotiates with the device.
  static constexpr std::uint16_t kMtu = 247;

  PhoneBridge(Storage& st, RouteLibrary& lib, RideIndex& index, ConfigChecks checks)
      : service_(st, lib, index, std::move(checks)) {}

  bool listen(std::uint16_t port) { return ws_.listen(port); }
  std::uint16_t port() const { return ws_.port(); }
  // ws://127.0.0.1:PORT/?t=TOKEN: the page needs the token, so other pages cannot connect.
  std::string url() const { return ws_.url(); }

  struct Result {
    bool connected = false;  // a page connected during this poll
    bool closed = false;     // the page went away during this poll
    std::optional<std::string> received;  // a route path, "settings.json" or "pages.json"
    std::vector<std::string> synced;  // names of the rides marked synced
  };
  // Serves for up to `timeout_ms`.
  Result poll(int timeout_ms);

 private:
  void send(const Outgoing& out);

  WsServer ws_;
  TransferService service_;
};

}  // namespace hog
