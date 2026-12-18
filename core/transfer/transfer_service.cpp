#include "core/transfer/transfer_service.hpp"

#include <algorithm>

namespace hog {

using namespace transfer;

namespace {

// The name is cut (at a UTF-8 character boundary) so the notification fits the MTU: before the
// phone asks for a larger one, 20 bytes of attribute value.
Bytes welcome(const std::string& name, std::uint16_t mtu) {
  std::size_t n = std::min<std::size_t>(name.size(), mtu > 5 ? mtu - 5u : 0u);
  while (n > 0 && n < name.size() && (static_cast<unsigned char>(name[n]) & 0xC0) == 0x80) --n;
  Bytes b{kWelcome, static_cast<std::uint8_t>(n)};
  b.insert(b.end(), name.begin(), name.begin() + static_cast<std::ptrdiff_t>(n));
  return b;
}

std::uint32_t read_u32(std::span<const std::uint8_t> b, std::size_t at) {
  return static_cast<std::uint32_t>(b[at]) | static_cast<std::uint32_t>(b[at + 1]) << 8 |
         static_cast<std::uint32_t>(b[at + 2]) << 16 | static_cast<std::uint32_t>(b[at + 3]) << 24;
}

}  // namespace

std::optional<std::string> TransferService::phone() const {
  if (pairing_ == nullptr || !key_) return std::nullopt;
  const auto i = pairing_->find(*key_);
  if (!i) return std::nullopt;
  return pairing_->phones()[*i].name;
}

bool TransferService::trusted() {
  if (pairing_ == nullptr) return true;
  if (key_ && pairing_->find(*key_)) return true;
  key_.reset();
  return false;
}

// HELLO: u8 key_len (16), key.
Outgoing TransferService::hello(std::span<const std::uint8_t> frame, std::uint16_t mtu) {
  Outgoing o;
  const std::size_t room = mtu > 6 ? mtu - 6u : 0u;
  if (pairing_ == nullptr) {
    o.control.push_back(welcome("Phone", mtu));
    return o;
  }
  key_.reset();
  if (frame.size() != 18 || frame[1] != 16) {
    o.control.push_back(error_note(kNotPaired, {}, room));
    return o;
  }
  const auto key = frame.subspan(2, 16);
  const auto i = pairing_->find(key);
  if (!i) {
    o.control.push_back(error_note(kNotPaired, {}, room));
    return o;
  }
  key_.emplace();
  std::copy(key.begin(), key.end(), key_->begin());
  o.control.push_back(welcome(pairing_->phones()[*i].name, mtu));
  return o;
}

// PAIR: u32 code, 16 byte key, u8 name_len, name.
Outgoing TransferService::pair(std::span<const std::uint8_t> frame, std::uint16_t mtu) {
  Outgoing o;
  const std::size_t room = mtu > 6 ? mtu - 6u : 0u;
  if (pairing_ == nullptr) {
    o.control.push_back(welcome("Phone", mtu));
    return o;
  }
  key_.reset();
  if (frame.size() < 22 || frame.size() != 22u + frame[21]) {
    o.control.push_back(error_note(kNotPaired, "bad pairing request", room));
    return o;
  }
  const auto key = frame.subspan(5, 16);
  const std::string_view name(reinterpret_cast<const char*>(frame.data() + 22), frame[21]);
  const PhonePairing::Pair r = pairing_->pair(read_u32(frame, 1), key, name);
  switch (r.result) {
    case PhonePairing::PairResult::kPaired: {
      key_.emplace();
      std::copy(key.begin(), key.end(), key_->begin());
      const std::string& n = pairing_->phones()[r.index].name;
      paired_ = n;
      o.control.push_back(welcome(n, mtu));
      break;
    }
    case PhonePairing::PairResult::kNotOpen:
      o.control.push_back(error_note(kNotPaired, "pairing is not open on the unit", room));
      break;
    case PhonePairing::PairResult::kWrongCode:
      o.control.push_back(error_note(
          kWrongCode, "wrong code, " + std::to_string(r.tries_left) + (r.tries_left == 1 ? " try left" : " tries left"),
          room));
      break;
    case PhonePairing::PairResult::kNewCode:
      o.control.push_back(error_note(kWrongCode, "wrong code, the unit shows a new one", room));
      break;
    case PhonePairing::PairResult::kClosed:
      o.control.push_back(error_note(kWrongCode, "too many wrong codes, pairing closed", room));
      break;
  }
  return o;
}

Outgoing TransferService::tick(std::uint32_t now_ms) {
  Outgoing o;
  if (touched_ || !(receiver_.busy() || sync_.busy())) {
    touched_ = false;
    last_ms_ = now_ms;
    return o;
  }
  if (now_ms - last_ms_ < kStallMs) return o;
  drop();
  o.control.push_back(error_note(kAborted, "timed out"));
  last_ms_ = now_ms;
  return o;
}

Outgoing TransferService::on_control(std::span<const std::uint8_t> frame, std::uint16_t mtu) {
  touched_ = true;
  Outgoing o;
  if (frame.empty()) return o;
  if (frame[0] == kHello) return hello(frame, mtu);
  if (frame[0] == kPair) return pair(frame, mtu);
  if (!trusted()) {
    // A transfer running when the phone was forgotten ends too.
    if (receiver_.busy() || sync_.busy()) drop();
    o.control.push_back(error_note(kNotPaired, {}, mtu > 6 ? mtu - 6u : 0u));
    return o;
  }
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
  if (!trusted()) {
    // Data from a phone that is not (or no longer) paired is dropped; its transfer ends.
    if (receiver_.busy()) receiver_.on_disconnect();
    return o;
  }
  o.control = receiver_.on_data(frame);
  return o;
}

void TransferService::on_disconnect() {
  key_.reset();
  drop();
}

void TransferService::drop() {
  receiver_.on_disconnect();
  sync_.on_disconnect();
}

}  // namespace hog
