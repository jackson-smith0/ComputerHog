#include "core/transfer/sync_server.hpp"

#include <algorithm>
#include <optional>

#include "core/transfer/crc32.hpp"
#include "core/transfer/route_receiver.hpp"

namespace hog {
namespace {

using namespace transfer;

constexpr std::uint16_t kMinMtu = 23;
constexpr std::size_t kMaxPayload = 510;

void put_u32(Bytes& b, std::uint32_t v) {
  for (int i = 0; i < 4; ++i) b.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
}

std::uint32_t read_u32(std::span<const std::uint8_t> b, std::size_t at) {
  return static_cast<std::uint32_t>(b[at]) | static_cast<std::uint32_t>(b[at + 1]) << 8 |
         static_cast<std::uint32_t>(b[at + 2]) << 16 | static_cast<std::uint32_t>(b[at + 3]) << 24;
}

// [op, len, name] with a ride file name as LIST shows them (is_ride_file_name).
std::optional<std::string> ride_name(std::span<const std::uint8_t> frame) {
  if (frame.size() < 2 || frame.size() != 2u + frame[1]) return std::nullopt;
  std::string n(frame.begin() + 2, frame.end());
  if (!is_ride_file_name(n)) return std::nullopt;
  return n;
}

}  // namespace

void SyncServer::reset() {
  active_ = false;
  path_.clear();
  text_.clear();
  text_.shrink_to_fit();
  size_ = sent_ = acked_ = 0;
  seq_ = 0;
  end_sent_ = false;
}

std::vector<std::string> SyncServer::take_marked() {
  std::vector<std::string> n = std::move(marked_);
  marked_.clear();
  return n;
}

void SyncServer::begin(std::uint32_t size, std::uint32_t crc, std::uint8_t kind, std::uint16_t mtu,
                       Outgoing& o) {
  active_ = true;
  size_ = size;
  sent_ = acked_ = 0;
  seq_ = 0;
  end_sent_ = false;
  payload_ = std::min<std::size_t>(std::max(mtu, kMinMtu) - 5, kMaxPayload);
  Bytes start{kOutStart};
  put_u32(start, size);
  put_u32(start, crc);
  start.push_back(kind);
  o.control.push_back(std::move(start));
  fill(o);
}

void SyncServer::fill(Outgoing& o) {
  if (!active_) return;
  std::size_t frames = 0;
  while (sent_ < size_ && sent_ - acked_ < kAckEveryBytes && frames++ < kFramesPerCall) {
    const std::size_t n = std::min<std::size_t>(
        {payload_, size_ - sent_, kAckEveryBytes - (sent_ - acked_)});
    Bytes f{static_cast<std::uint8_t>(seq_), static_cast<std::uint8_t>(seq_ >> 8)};
    if (path_.empty()) {
      f.insert(f.end(), text_.begin() + sent_, text_.begin() + sent_ + n);
    } else {
      const auto chunk = st_.read_at(path_, sent_, n);
      if (!chunk || chunk->size() != n) {
        // Deleted since LIST, or the storage failed.
        const bool gone = !st_.exists(path_);
        reset();
        o.control.push_back(gone ? error_note(kNoSuchRide) : error_note(kWriteFailed, "could not read the ride", payload_ - 1));
        return;
      }
      f.insert(f.end(), chunk->begin(), chunk->end());
    }
    o.out.push_back(std::move(f));
    sent_ += static_cast<std::uint32_t>(n);
    ++seq_;
  }
  if (sent_ == size_ && !end_sent_) {
    o.control.push_back(Bytes{kOutEnd});
    reset();
  }
}

Outgoing SyncServer::pump() {
  Outgoing o;
  fill(o);
  return o;
}

Outgoing SyncServer::on_control(std::span<const std::uint8_t> frame, std::uint16_t mtu) {
  Outgoing o;
  if (frame.empty()) return o;
  const std::uint8_t op = frame[0];
  if (op == kAckIn) {
    if (active_ && frame.size() == 5) {
      acked_ = std::min(read_u32(frame, 1), sent_);
      fill(o);
    }
    return o;
  }
  if (op == kAbort) {
    reset();
    return o;
  }
  if (op != kList && op != kGet && op != kMarkSynced && op != kReadSettings) return o;
  if (active_) {
    o.control.push_back(error_note(kBusy));
    return o;
  }
  if (op == kReadSettings) {
    // Small (checked at 64 KiB on the way in), so it is sent from memory. No file: "{}", which
    // the phone reads as every setting at its default.
    const auto file = st_.read("settings.json");
    text_ = file ? std::string(file->begin(), file->end()) : std::string("{}");
    const auto* p = reinterpret_cast<const std::uint8_t*>(text_.data());
    begin(static_cast<std::uint32_t>(text_.size()), crc32(std::span(p, text_.size())),
          kOutKindSettings, mtu, o);
    return o;
  }
  if (op == kList) {
    // Only LIST describes rides it has not read yet; GET and MARK_SYNCED look up one ride.
    index_.refresh();
    text_ = index_.to_json();
    const auto* p = reinterpret_cast<const std::uint8_t*>(text_.data());
    begin(static_cast<std::uint32_t>(text_.size()),
          crc32(std::span(p, text_.size())), kOutKindIndex, mtu, o);
    return o;
  }
  const auto name = ride_name(frame);
  if (op == kMarkSynced) {
    // A ride not described yet (no LIST since start-up) is described first: only that one.
    if (!name || (!index_.mark_synced(*name) && !(index_.current(*name) && index_.mark_synced(*name)))) {
      o.control.push_back(error_note(kNoSuchRide));
      return o;
    }
    marked_.push_back(*name);
    Bytes done{kDone, static_cast<std::uint8_t>(name->size())};
    done.insert(done.end(), name->begin(), name->end());
    o.control.push_back(std::move(done));
    return o;
  }
  const auto ride = name ? index_.current(*name) : std::nullopt;
  if (!ride) {
    o.control.push_back(error_note(kNoSuchRide));
    return o;
  }
  path_ = "rides/" + *name;
  begin(ride->size, ride->crc, kOutKindFit, mtu, o);
  return o;
}

}  // namespace hog
