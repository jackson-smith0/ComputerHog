#include "platform/sim/phone_bridge.hpp"

#include <span>

namespace hog {

namespace {

constexpr std::uint8_t kControlWrite = 0x00;
constexpr std::uint8_t kDataWrite = 0x01;
constexpr std::uint8_t kControlNote = 0x10;
constexpr std::uint8_t kOutNote = 0x11;

}  // namespace

void WsPhoneRadio::serve(int timeout_ms) {
  for (WsServer::Event& ev : ws_.poll(timeout_ms)) {
    PhoneRadioEvent e;
    if (ev.kind == WsServer::Event::kConnected) {
      e.kind = PhoneRadioEvent::Kind::kConnected;
      e.mtu = kMtu;
    } else if (ev.kind == WsServer::Event::kClosed) {
      e.kind = PhoneRadioEvent::Kind::kDisconnected;
    } else if (!ev.data.empty() && (ev.data[0] == kControlWrite || ev.data[0] == kDataWrite)) {
      e.kind = ev.data[0] == kControlWrite ? PhoneRadioEvent::Kind::kControl : PhoneRadioEvent::Kind::kData;
      e.data.assign(ev.data.begin() + 1, ev.data.end());
    } else {
      continue;
    }
    events_.push_back(std::move(e));
  }
}

void WsPhoneRadio::poll(std::vector<PhoneRadioEvent>& out) {
  for (PhoneRadioEvent& e : events_) out.push_back(std::move(e));
  events_.clear();
}

void WsPhoneRadio::notify(bool out, std::span<const std::uint8_t> bytes) {
  std::vector<std::uint8_t> msg;
  msg.reserve(bytes.size() + 1);
  msg.push_back(out ? kOutNote : kControlNote);
  msg.insert(msg.end(), bytes.begin(), bytes.end());
  ws_.send(msg);
}

PhoneBridge::Result PhoneBridge::poll(int timeout_ms, Millis now) {
  radio_.serve(timeout_ms);
  return link_.poll(now);
}

}  // namespace hog
