#include "platform/sim/phone_bridge.hpp"

#include <chrono>
#include <span>

namespace hog {

namespace {

constexpr std::uint8_t kControlWrite = 0x00;
constexpr std::uint8_t kDataWrite = 0x01;
constexpr std::uint8_t kControlNote = 0x10;
constexpr std::uint8_t kOutNote = 0x11;

bool is_out_end(const Bytes& note) {
  return !note.empty() && note[0] == transfer::kOutEnd;
}

}  // namespace

void PhoneBridge::send(const Outgoing& out) {
  auto frame = [&](std::uint8_t channel, const Bytes& body) {
    Bytes msg;
    msg.reserve(body.size() + 1);
    msg.push_back(channel);
    msg.insert(msg.end(), body.begin(), body.end());
    ws_.send(msg);
  };
  // A phone sees OUT_START before the first Out frame and OUT_END after the last one, as the
  // radio code will order them: notes first, then Out frames, then OUT_END.
  for (const Bytes& n : out.control) {
    if (!is_out_end(n)) frame(kControlNote, n);
  }
  for (const Bytes& f : out.out) frame(kOutNote, f);
  for (const Bytes& n : out.control) {
    if (is_out_end(n)) frame(kControlNote, n);
  }
}

PhoneBridge::Result PhoneBridge::poll(int timeout_ms) {
  Result r;
  for (WsServer::Event& ev : ws_.poll(timeout_ms)) {
    if (ev.kind == WsServer::Event::kConnected) {
      r.connected = true;
    } else if (ev.kind == WsServer::Event::kClosed) {
      service_.on_disconnect();
      r.closed = true;
    } else if (!ev.data.empty()) {
      const std::span<const std::uint8_t> body{ev.data.data() + 1, ev.data.size() - 1};
      if (ev.data[0] == kControlWrite) {
        send(service_.on_control(body, kMtu));
      } else if (ev.data[0] == kDataWrite) {
        send(service_.on_data(body));
      }
    }
  }
  const auto now = std::chrono::steady_clock::now().time_since_epoch();
  send(service_.tick(static_cast<std::uint32_t>(
      std::chrono::duration_cast<std::chrono::milliseconds>(now).count())));
  if (ws_.has_client()) {
    for (;;) {
      Outgoing more = service_.pump();
      if (more.control.empty() && more.out.empty()) break;
      send(more);
    }
  }
  r.received = service_.take_received();
  r.synced = service_.take_synced();
  return r;
}

}  // namespace hog
