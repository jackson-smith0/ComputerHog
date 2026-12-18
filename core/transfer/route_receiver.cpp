#include "core/transfer/route_receiver.hpp"

#include <algorithm>
#include <cstring>

#include "core/transfer/crc32.hpp"

namespace hog {
namespace {

using Bytes = std::vector<std::uint8_t>;
using namespace transfer;

constexpr std::uint16_t kMinMtu = 23;
constexpr std::uint16_t kMaxPayload = 510;  // 512-byte attribute limit less the sequence number

std::uint32_t read_u32(std::span<const std::uint8_t> b, std::size_t at) {
  return static_cast<std::uint32_t>(b[at]) | static_cast<std::uint32_t>(b[at + 1]) << 8 |
         static_cast<std::uint32_t>(b[at + 2]) << 16 | static_cast<std::uint32_t>(b[at + 3]) << 24;
}

Bytes ack(std::uint32_t received) {
  Bytes b{kAck};
  for (int i = 0; i < 4; ++i) b.push_back(static_cast<std::uint8_t>(received >> (8 * i)));
  return b;
}

const char* message(Error e) {
  switch (e) {
    case kTooLarge: return "too large";
    case kBadSequence: return "bad sequence";
    case kSizeMismatch: return "size mismatch";
    case kBadCrc: return "bad CRC";
    case kNotARoute: return "not a route file";
    case kWriteFailed: return "storage full or write failed";
    case kBusy: return "busy";
    case kAborted: return "aborted";
    case kBadSettings: return "file has errors";
    case kNoSuchRide: return "no such ride";
    case kNotPaired: return "not paired";
    case kWrongCode: return "wrong code";
  }
  return "";
}

}  // namespace

Bytes transfer::error_note(Error e, std::string_view text, std::size_t max_message) {
  std::string_view m = text.empty() ? std::string_view(message(e)) : text;
  std::size_t n = std::min({m.size(), max_message, std::size_t{255}});
  // Never cut a UTF-8 character in half.
  if (n < m.size()) {
    while (n > 0 && (static_cast<unsigned char>(m[n]) & 0xC0) == 0x80) --n;
  }
  Bytes b{kError, static_cast<std::uint8_t>(e), static_cast<std::uint8_t>(n)};
  b.insert(b.end(), m.begin(), m.begin() + static_cast<std::ptrdiff_t>(n));
  return b;
}

namespace {
Bytes error(Error e) { return transfer::error_note(e); }
}  // namespace

void RouteReceiver::drop() {
  st_.remove(kPartPath);
  t_.reset();
}

Bytes RouteReceiver::fail(Error e) {
  drop();
  return error(e);
}

std::vector<Bytes> RouteReceiver::on_control(std::span<const std::uint8_t> frame, std::uint16_t mtu) {
  if (frame.empty()) return {};
  switch (frame[0]) {
    case kStart:
      // A second phone (or a retry) must not break the transfer already running.
      if (t_) return {error(kBusy)};
      return start(frame, mtu);
    case kEnd:
      if (!t_) return {error(kBadSequence)};
      return finish();
    case kAbort:
      if (!t_) return {};
      return {fail(kAborted)};
    default:
      return {};
  }
}

std::vector<Bytes> RouteReceiver::start(std::span<const std::uint8_t> frame, std::uint16_t mtu) {
  // op, size, crc, format, name length
  constexpr std::size_t kHeader = 1 + 4 + 4 + 1 + 1;
  if (frame.size() < kHeader || frame.size() < kHeader + frame[10] || frame[10] > kMaxNameBytes) {
    return {error(kNotARoute)};
  }
  Transfer t;
  t.size = read_u32(frame, 1);
  t.crc = read_u32(frame, 5);
  const std::uint8_t format = frame[9];
  t.name.assign(reinterpret_cast<const char*>(frame.data() + kHeader), frame[10]);
  const bool config = format == kFormatSettings || format == kFormatPages || format == kFormatRwgps;
  if (format > 2 && !config) return {error(kNotARoute)};
  if (config && !check_for(format)) return {error(kNotARoute)};
  if (t.size > (config ? kMaxConfigBytes : kMaxFileBytes)) return {error(kTooLarge)};
  if (t.size == 0) return {error(kSizeMismatch)};
  t.format = format;
  t.running_crc = kCrc32Init;
  t.mtu = std::max(mtu, kMinMtu);

  st_.remove(kPartPath);  // left over from a power cut
  t_ = std::move(t);
  const std::uint16_t payload =
      static_cast<std::uint16_t>(std::min<int>(std::max(mtu, kMinMtu) - 5, kMaxPayload));
  return {Bytes{kReady, static_cast<std::uint8_t>(payload), static_cast<std::uint8_t>(payload >> 8)}};
}

std::vector<Bytes> RouteReceiver::on_data(std::span<const std::uint8_t> frame) {
  // Frames that arrive after an error or a drop are ignored: the phone has been told already.
  if (!t_) return {};
  if (frame.size() < 2) return {fail(kBadSequence)};
  const std::uint16_t seq = static_cast<std::uint16_t>(frame[0] | frame[1] << 8);
  if (seq != t_->next_seq) return {fail(kBadSequence)};
  const std::span<const std::uint8_t> payload = frame.subspan(2);
  if (t_->received + payload.size() > t_->size) return {fail(kSizeMismatch)};
  if (!payload.empty() && !st_.append(kPartPath, payload)) return {fail(kWriteFailed)};

  const std::uint32_t before = t_->received;
  t_->received += static_cast<std::uint32_t>(payload.size());
  t_->running_crc = crc32_update(t_->running_crc, payload);
  ++t_->next_seq;
  if (t_->received / kAckEveryBytes != before / kAckEveryBytes) return {ack(t_->received)};
  return {};
}

std::vector<Bytes> RouteReceiver::finish() {
  if (t_->received != t_->size) return {fail(kSizeMismatch)};
  if (crc32_final(t_->running_crc) != t_->crc) return {fail(kBadCrc)};
  const auto bytes = st_.read(kPartPath);
  if (!bytes || bytes->size() != t_->size) return {fail(kWriteFailed)};
  std::string path;
  const bool config = t_->format == kFormatSettings || t_->format == kFormatPages || t_->format == kFormatRwgps;
  if (config) {
    const std::string_view text(reinterpret_cast<const char*>(bytes->data()), bytes->size());
    std::string why;
    if (!check_for(t_->format)(text, why)) {
      // The first problem goes to the phone, so the rider can see what to fix: as much of it
      // as fits one notification (3 bytes of attribute header, 3 of ERROR header).
      const std::size_t room = static_cast<std::size_t>(t_->mtu) - 6;
      drop();
      return {error_note(kBadSettings, why, room)};
    }
    path = t_->format == kFormatSettings ? "settings.json" : t_->format == kFormatPages ? "pages.json" : "rwgps.json";
  } else {
    if (!parse_course(*bytes, t_->name)) return {fail(kNotARoute)};
    const std::optional<std::string> saved = lib_.save_new(t_->name, static_cast<CourseFormat>(t_->format), *bytes);
    if (!saved) return {fail(kWriteFailed)};
    path = *saved;
  }
  if (config && !st_.write_atomic(path, *bytes)) return {fail(kWriteFailed)};
  const std::uint32_t received = t_->received;
  drop();
  received_ = path;

  const std::string file = path.substr(path.rfind('/') + 1);
  Bytes done{kDone, static_cast<std::uint8_t>(file.size())};
  done.insert(done.end(), file.begin(), file.end());
  return {ack(received), done};
}

void RouteReceiver::on_disconnect() {
  if (t_) drop();
}

std::optional<std::string> RouteReceiver::take_received() {
  std::optional<std::string> out = std::move(received_);
  received_.reset();
  return out;
}

}  // namespace hog
