#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/nav/route_library.hpp"
#include "hal/storage.hpp"

// The device side of the Bluetooth route transfer (docs/phone-transfer-protocol.md). The radio
// code hands it the bytes written to the control and data characteristics and sends back the
// notifications it returns.
namespace hog {

namespace transfer {

inline constexpr const char* kServiceUuid = "6b1e0001-7a3c-4c1e-9d2a-0c0ffee0a1b2";
inline constexpr const char* kControlUuid = "6b1e0002-7a3c-4c1e-9d2a-0c0ffee0a1b2";
inline constexpr const char* kDataUuid = "6b1e0003-7a3c-4c1e-9d2a-0c0ffee0a1b2";
inline constexpr const char* kOutUuid = "6b1e0004-7a3c-4c1e-9d2a-0c0ffee0a1b2";

enum Op : std::uint8_t {
  kStart = 0x01,
  kEnd = 0x02,
  kAbort = 0x03,
  kList = 0x04,
  kGet = 0x05,
  kMarkSynced = 0x06,
  kAckIn = 0x07,
  kReadSettings = 0x08,
  kHello = 0x09,
  kPair = 0x0A,
};
enum Note : std::uint8_t {
  kReady = 0x10,
  kAck = 0x11,
  kDone = 0x12,
  kError = 0x13,
  kOutStart = 0x14,
  kOutEnd = 0x15,
  kWelcome = 0x16,
};
enum OutKind : std::uint8_t { kOutKindIndex = 0, kOutKindFit = 1, kOutKindSettings = 2 };
enum Error : std::uint8_t {
  kTooLarge = 1,
  kBadSequence = 2,
  kSizeMismatch = 3,
  kBadCrc = 4,
  kNotARoute = 5,
  kWriteFailed = 6,
  kBusy = 7,
  kAborted = 8,
  kBadSettings = 9,
  kNoSuchRide = 10,
  kNotPaired = 11,
  kWrongCode = 12,
};

// An ERROR notification: [0x13, code, len, message]. The message is the code's own unless one
// is given; it is cut (at a UTF-8 character boundary) to `max_message` bytes, so the whole
// notification fits the MTU (mtu - 3 bytes of attribute value).
std::vector<std::uint8_t> error_note(Error e, std::string_view message = {},
                                     std::size_t max_message = 255);

inline constexpr std::uint32_t kMaxFileBytes = 4u * 1024 * 1024;
inline constexpr std::uint32_t kAckEveryBytes = 4096;
inline constexpr std::size_t kMaxNameBytes = 64;
inline constexpr std::uint32_t kMaxConfigBytes = 64u * 1024;
// START formats beyond the route formats 0 to 2 (CourseFormat).
inline constexpr std::uint8_t kFormatSettings = 3;
inline constexpr std::uint8_t kFormatPages = 4;
// A Ride with GPS sign-in handed over by the phone page, saved as rwgps.json.
inline constexpr std::uint8_t kFormatRwgps = 5;

}  // namespace transfer

// Checks a settings.json or pages.json the phone sent. False, with the reason, if it has any
// error: the file is then refused and the device keeps its current one.
using ConfigCheck = std::function<bool(std::string_view text, std::string& why)>;
struct ConfigChecks {
  ConfigCheck settings;
  ConfigCheck pages;
  ConfigCheck rwgps;
};

class RouteReceiver {
 public:
  static constexpr const char* kPartPath = "routes/incoming.part";

  // Without checks, settings and pages files are refused.
  RouteReceiver(Storage& st, RouteLibrary& lib, ConfigChecks checks = {})
      : st_(st), lib_(lib), checks_(std::move(checks)) {}
  bool busy() const { return t_.has_value(); }

  // Each returns the notifications to send, in order.
  std::vector<std::vector<std::uint8_t>> on_control(std::span<const std::uint8_t> frame,
                                                    std::uint16_t mtu);
  std::vector<std::vector<std::uint8_t>> on_data(std::span<const std::uint8_t> frame);
  // The check for a settings (3), pages (4) or Ride with GPS sign-in (5) file.
  const ConfigCheck& check_for(std::uint8_t format) const {
    return format == transfer::kFormatSettings ? checks_.settings
         : format == transfer::kFormatPages    ? checks_.pages
                                               : checks_.rwgps;
  }
  // Drops the partial file.
  void on_disconnect();
  // Path of a route saved since the last call.
  std::optional<std::string> take_received();

 private:
  struct Transfer {
    std::uint32_t size = 0;
    std::uint32_t crc = 0;
    std::uint8_t format = 0;
    std::string name;
    std::uint16_t next_seq = 0;
    std::uint32_t received = 0;
    std::uint32_t running_crc = 0;
    std::uint16_t mtu = 23;
  };

  std::vector<std::uint8_t> fail(transfer::Error e);
  std::vector<std::vector<std::uint8_t>> start(std::span<const std::uint8_t> frame, std::uint16_t mtu);
  std::vector<std::vector<std::uint8_t>> finish();
  void drop();

  Storage& st_;
  RouteLibrary& lib_;
  ConfigChecks checks_;
  std::optional<Transfer> t_;
  std::optional<std::string> received_;
};

}  // namespace hog
