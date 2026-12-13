#include "core/transfer/transfer_service.hpp"

namespace hog {

using namespace transfer;

Outgoing TransferService::tick(std::uint32_t now_ms) {
  Outgoing o;
  if (touched_ || !(receiver_.busy() || sync_.busy())) {
    touched_ = false;
    last_ms_ = now_ms;
    return o;
  }
  if (now_ms - last_ms_ < kStallMs) return o;
  on_disconnect();
  o.control.push_back(error_note(kAborted, "timed out"));
  last_ms_ = now_ms;
  return o;
}

Outgoing TransferService::on_control(std::span<const std::uint8_t> frame, std::uint16_t mtu) {
  touched_ = true;
  Outgoing o;
  if (frame.empty()) return o;
  switch (frame[0]) {
    case kStart:
      if (sync_.busy()) {
        o.control.push_back(error_note(kBusy));
        return o;
      }
      o.control = receiver_.on_control(frame, mtu);
      return o;
    case kEnd:
      o.control = receiver_.on_control(frame, mtu);
      return o;
    case kAbort:
      if (receiver_.busy()) o.control = receiver_.on_control(frame, mtu);
      if (sync_.busy()) sync_.on_control(frame, mtu);
      return o;
    case kList:
    case kGet:
    case kMarkSynced:
    case kReadSettings:
      if (receiver_.busy()) {
        o.control.push_back(error_note(kBusy));
        return o;
      }
      return sync_.on_control(frame, mtu);
    case kAckIn:
      return sync_.on_control(frame, mtu);
    default:
      return o;
  }
}

Outgoing TransferService::on_data(std::span<const std::uint8_t> frame) {
  touched_ = true;
  Outgoing o;
  o.control = receiver_.on_data(frame);
  return o;
}

void TransferService::on_disconnect() {
  receiver_.on_disconnect();
  sync_.on_disconnect();
}

}  // namespace hog
