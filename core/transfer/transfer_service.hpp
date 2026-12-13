#pragma once

#include <optional>
#include <string>

#include "core/nav/route_library.hpp"
#include "core/transfer/ride_index.hpp"
#include "core/transfer/route_receiver.hpp"
#include "core/transfer/sync_server.hpp"

namespace hog {

// Everything the phone does over Bluetooth, behind one object the radio code feeds: routes,
// settings and pages in (RouteReceiver), the ride list and rides out (SyncServer). One
// operation runs at a time; another request meanwhile gets the busy error.
class TransferService {
 public:
  // A transfer that has not moved for this long (no frame from the phone and none sent to it) is
  // dropped, so a phone that went quiet without disconnecting cannot keep the service busy. A
  // slow link that is still taking Out frames is not dropped.
  static constexpr std::uint32_t kStallMs = 30000;

  TransferService(Storage& st, RouteLibrary& lib, RideIndex& index, ConfigChecks checks)
      : receiver_(st, lib, std::move(checks)), sync_(st, index) {}

  Outgoing on_control(std::span<const std::uint8_t> frame, std::uint16_t mtu);
  Outgoing on_data(std::span<const std::uint8_t> frame);
  Outgoing pump() {
    Outgoing o = sync_.pump();
    if (!o.out.empty()) touched_ = true;
    return o;
  }
  // Call now and then with a millisecond clock. Drops a stalled transfer and returns the ERROR
  // (8, "timed out") to send.
  Outgoing tick(std::uint32_t now_ms);
  void on_disconnect();
  // A route path, "settings.json" or "pages.json" saved since the last call.
  std::optional<std::string> take_received() { return receiver_.take_received(); }
  // Names of the rides marked synced since the last call.
  std::vector<std::string> take_synced() { return sync_.take_marked(); }

 private:
  RouteReceiver receiver_;
  SyncServer sync_;
  bool touched_ = true;  // a frame came from the phone, or went out to it, since the last tick
  std::uint32_t last_ms_ = 0;
};

}  // namespace hog
