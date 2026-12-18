#pragma once

#include <optional>
#include <string>
#include <vector>

#include "core/transfer/phone_pairing.hpp"
#include "core/transfer/transfer_service.hpp"
#include "hal/phone_radio.hpp"

namespace hog {

// Runs the phone service (TransferService) over a PhoneRadio on the main loop: feeds it what the
// phone writes, sends what it answers in the order the phone expects, streams Out frames as the
// radio takes them, and advertises while a phone is paired or pairing is open.
class PhoneLink {
 public:
  // Out frames waiting in the radio at most; more are asked from the service as these go.
  static constexpr std::size_t kMaxQueued = 16;

  // `pairing` null: every phone is trusted and the unit always advertises (the simulator's
  // headless bridge, a local tool).
  PhoneLink(PhoneRadio& radio, Storage& st, RouteLibrary& lib, RideIndex& index, ConfigChecks checks,
            PhonePairing* pairing);

  struct Result {
    std::optional<std::string> received;  // a route path, "settings.json", "pages.json" or "rwgps.json"
    std::vector<std::string> synced;      // names of the rides marked synced
    std::optional<std::string> paired;    // a phone that just paired (its name)
  };
  Result poll(Millis now);

  // The paired phone connected now, if any.
  std::optional<std::string> phone() const { return service_.phone(); }
  bool connected() const { return connected_; }
  // A transfer is running on the connection now.
  bool busy() const { return connected_ && service_.busy(); }

 private:
  void send(const Outgoing& o);
  void advertise();

  PhoneRadio& radio_;
  PhonePairing* pairing_;
  TransferService service_;
  std::vector<PhoneRadioEvent> events_;
  bool connected_ = false;
  std::uint16_t mtu_ = 23;
  std::optional<PhoneRadio::Advertise> advertising_;
};

}  // namespace hog
