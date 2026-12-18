#include "core/transfer/phone_link.hpp"

namespace hog {

PhoneLink::PhoneLink(PhoneRadio& radio, Storage& st, RouteLibrary& lib, RideIndex& index,
                     ConfigChecks checks, PhonePairing* pairing)
    : radio_(radio), pairing_(pairing), service_(st, lib, index, std::move(checks)) {
  service_.set_pairing(pairing_);
}

void PhoneLink::send(const Outgoing& o) {
  // A phone sees OUT_START before the first Out frame and OUT_END after the last one: notes
  // first, then Out frames, then OUT_END.
  auto is_out_end = [](const Bytes& n) { return !n.empty() && n[0] == transfer::kOutEnd; };
  for (const Bytes& n : o.control) {
    if (!is_out_end(n)) radio_.notify(false, n);
  }
  for (const Bytes& f : o.out) radio_.notify(true, f);
  for (const Bytes& n : o.control) {
    if (is_out_end(n)) radio_.notify(false, n);
  }
}

void PhoneLink::advertise() {
  using A = PhoneRadio::Advertise;
  const A want = pairing_ == nullptr || pairing_->is_open() ? A::kFast
                 : pairing_->phones().empty()          ? A::kOff
                                                       : A::kSlow;
  if (advertising_ == want) return;
  advertising_ = want;
  radio_.set_advertising(want);
}

PhoneLink::Result PhoneLink::poll(Millis now) {
  Result r;
  if (pairing_ != nullptr) pairing_->tick(now);
  advertise();
  events_.clear();
  radio_.poll(events_);
  for (PhoneRadioEvent& e : events_) {
    switch (e.kind) {
      case PhoneRadioEvent::Kind::kConnected:
        connected_ = true;
        mtu_ = e.mtu;
        break;
      case PhoneRadioEvent::Kind::kMtu:
        mtu_ = e.mtu;
        break;
      case PhoneRadioEvent::Kind::kControl:
        send(service_.on_control(e.data, mtu_));
        break;
      case PhoneRadioEvent::Kind::kData:
        send(service_.on_data(e.data));
        break;
      case PhoneRadioEvent::Kind::kDisconnected:
        connected_ = false;
        mtu_ = 23;
        service_.on_disconnect();
        break;
    }
  }
  send(service_.tick(static_cast<std::uint32_t>(now)));
  if (connected_) {
    while (radio_.queued() < kMaxQueued) {
      const Outgoing more = service_.pump();
      if (more.control.empty() && more.out.empty()) break;
      send(more);
    }
  }
  r.received = service_.take_received();
  r.synced = service_.take_synced();
  r.paired = service_.take_paired();
  return r;
}

}  // namespace hog
