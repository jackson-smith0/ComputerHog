#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "core/transfer/ride_index.hpp"
#include "hal/storage.hpp"

namespace hog {

using Bytes = std::vector<std::uint8_t>;

// What to send back: notifications on the control characteristic, then frames on Out.
struct Outgoing {
  std::vector<Bytes> control;
  std::vector<Bytes> out;
};

// Sends the ride index and ride files to the phone (docs/phone-transfer-protocol.md): LIST,
// GET and MARK_SYNCED. Files are read one frame at a time and at most 4096 bytes go out past
// the phone's last ACK_IN.
class SyncServer {
 public:
  // Most Out frames one call returns, so a small MTU never means a whole window of frames in
  // memory at once: the radio code calls pump() again as it sends them.
  static constexpr std::size_t kFramesPerCall = 8;

  SyncServer(Storage& st, RideIndex& index) : st_(st), index_(index) {}

  Outgoing on_control(std::span<const std::uint8_t> frame, std::uint16_t mtu);
  // More Out frames, as far as the window allows, at most kFramesPerCall.
  Outgoing pump();
  bool busy() const { return active_; }
  void on_disconnect() { reset(); }
  // Names of the rides marked synced since the last call.
  std::vector<std::string> take_marked();

 private:
  void begin(std::uint32_t size, std::uint32_t crc, std::uint8_t kind, std::uint16_t mtu,
             Outgoing& o);
  void fill(Outgoing& o);
  void reset();

  Storage& st_;
  RideIndex& index_;
  bool active_ = false;
  std::string path_;    // file being sent, or empty when sending text_
  std::string text_;    // the ride index or settings.json, sent from memory
  std::uint32_t size_ = 0, sent_ = 0, acked_ = 0;
  std::uint16_t seq_ = 0;
  std::size_t payload_ = 20;
  bool end_sent_ = false;
  std::vector<std::string> marked_;
};

}  // namespace hog
