#pragma once

#include <array>
#include <optional>
#include <string>

#include "core/nav/route_library.hpp"
#include "core/transfer/phone_pairing.hpp"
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

  // With pairing set, a connection must first send HELLO with a paired phone's key (or PAIR
  // with the code the unit shows); anything else before that gets ERROR 11, not paired. Without
  // it every connection is trusted (tests). The service does not own it.
  void set_pairing(PhonePairing* pairing) { pairing_ = pairing; }
  // The paired phone using this connection, once HELLO or PAIR went through.
  std::optional<std::string> phone() const;
  // A phone that paired since the last call (its name).
  std::optional<std::string> take_paired() {
    auto p = std::move(paired_);
    paired_.reset();
    return p;
  }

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
  // A route, settings, pages or ride is going across now.
  bool busy() const { return receiver_.busy() || sync_.busy(); }
  // A route path, "settings.json", "pages.json" or "rwgps.json" saved since the last call.
  std::optional<std::string> take_received() { return receiver_.take_received(); }
  // Names of the rides marked synced since the last call.
  std::vector<std::string> take_synced() { return sync_.take_marked(); }

 private:
  RouteReceiver receiver_;
  SyncServer sync_;
  // False if pairing is required and this connection has not shown a paired key, or the
  // phone was forgotten since.
  bool trusted();
  // Ends the transfer running, if any, keeping the connection's pairing.
  void drop();
  Outgoing hello(std::span<const std::uint8_t> frame, std::uint16_t mtu);
  Outgoing pair(std::span<const std::uint8_t> frame, std::uint16_t mtu);

  PhonePairing* pairing_ = nullptr;
  std::optional<std::array<std::uint8_t, 16>> key_;  // shown by this connection
  std::optional<std::string> paired_;
  bool touched_ = true;  // a frame came from the phone, or went out to it, since the last tick
  std::uint32_t last_ms_ = 0;
};

}  // namespace hog
