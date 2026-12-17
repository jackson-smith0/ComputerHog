#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/ride/ride_engine.hpp"
#include "core/sensors/ble_parsers.hpp"
#include "core/util/time.hpp"
#include "hal/ble_central.hpp"
#include "hal/storage.hpp"

namespace hog {

enum class SensorKind { kHeartRate, kPower, kSpeedCadence };

// "Heart rate", "Power", "Speed/cadence".
const char* sensor_kind_name(SensorKind k);
// The kind a device offers from its advertised services: power first (a power meter or trainer
// that also offers speed and cadence is used for power), then speed/cadence, then heart rate.
std::optional<SensorKind> sensor_kind_from_services(const std::vector<std::uint16_t>& services);

struct PairedSensor {
  std::string name;
  BleAddress address;
  SensorKind kind = SensorKind::kHeartRate;

  bool operator==(const PairedSensor&) const = default;
};

struct SensorsLoad {
  std::vector<PairedSensor> sensors;
  std::vector<std::string> errors;  // one line per entry skipped
};
// Reads sensors.json. Empty text (no file yet) gives no sensors and no errors.
SensorsLoad parse_sensors_json(std::string_view json);
std::string write_sensors_json(const std::vector<PairedSensor>& sensors);

// A sensor heard while searching that is not paired yet.
struct FoundSensor {
  BleAddress address;
  std::string name;  // the advertised name, or "Sensor C4:7C" until one is heard
  SensorKind kind = SensorKind::kHeartRate;
  int rssi = -127;
};

enum class LinkState { kSearching, kConnecting, kConnected };

struct SensorStatus {
  PairedSensor sensor;
  LinkState state = LinkState::kSearching;
  std::optional<int> battery_pct;
};

// Pairs, remembers and reconnects Bluetooth sensors, and feeds their readings into the ride
// engine. Everything runs from poll() on the main loop.
//
// Reconnecting: while any paired sensor is not connected the radio scans (passively, to save
// power), and a sensor is connected to as soon as it is heard. A sensor that is away (strap in
// a drawer) costs nothing but the scan, and one that drops mid-ride comes back by itself.
class SensorManager {
 public:
  static constexpr const char* kFile = "sensors.json";
  // One heart rate strap, one power meter and two speed/cadence sensors: as many as the radio
  // keeps for sensors (CONFIG_BT_NIMBLE_MAX_CONNECTIONS less the phone link), so every paired
  // sensor can be connected.
  static constexpr std::size_t kMaxPaired = 4;
  static constexpr std::size_t kMaxSpeedCadence = 2;
  static constexpr std::size_t kMaxFound = 20;
  // An attempt that has not reached kReady by then is given up and tried again later.
  static constexpr Millis kConnectTimeoutMs = 15000;
  // A sensor that just failed is not tried again for this long, so another one can go first.
  // The wait doubles with each failure in a row (a sensor busy with another head unit), up to
  // kMaxRetryDelayMs, and starts again once it connects.
  static constexpr Millis kRetryDelayMs = 3000;
  static constexpr Millis kMaxRetryDelayMs = 60000;
  // Wheel and crank data come from one sensor at a time; another takes over after this long
  // without data from it (as the engine's own staleness).
  static constexpr Millis kSourceStaleMs = 3000;

  // `storage` may be null (nothing is kept).
  SensorManager(BleCentral& central, Storage* storage, RideEngine& engine);

  // Reads sensors.json; problems are returned (one line each) and those entries skipped.
  std::vector<std::string> load();
  // Takes the radio's events, feeds readings to the engine and runs the reconnect logic.
  void poll(Millis now);

  // Searching for new sensors, for the "Add sensor" list. The search also connects paired
  // sensors as usual.
  void start_search();
  void stop_search();
  bool searching() const { return searching_; }
  const std::vector<FoundSensor>& found() const { return found_; }
  // Pairs a sensor from found(): remembered in sensors.json and connected to as soon as it is
  // heard again. A sensor of a kind that allows only one (heart rate, power) replaces the
  // paired one. False if it is not in the list or it does not fit (see can_pair()).
  bool pair(const BleAddress& address);
  // False for a third speed/cadence sensor: one of the two must be forgotten first.
  bool can_pair(SensorKind kind) const;
  // Forgets paired sensor `index` (in the order of status()) and drops its link.
  void forget(std::size_t index);

  std::vector<SensorStatus> status() const;
  std::size_t paired_count() const { return links_.size(); }
  std::size_t connected_count() const;
  // Changes whenever found() or status() would read differently, so screens know to redraw.
  std::uint32_t revision() const { return revision_; }

 private:
  struct Link {
    PairedSensor sensor;
    LinkState state = LinkState::kSearching;
    int conn = -1;
    Millis attempt_at = 0;   // when the current attempt began
    Millis retry_after = 0;  // no new attempt before this
    std::optional<int> battery_pct;
    int failures = 0;  // attempts in a row that did not reach kReady
    CscDecoder csc;
    PowerDecoder power;
  };
  // The one link wheel (or crank) data is taken from: two wheel sources would add the distance
  // twice (a trainer that reports speed and a speed sensor on the same wheel).
  struct Source {
    std::optional<BleAddress> address;
    Millis last = 0;
  };
  static bool accept(Source& src, const BleAddress& from, Millis now);
  struct Heard {
    BleAddress address;
    std::string name;
    std::vector<std::uint16_t> services;
    int rssi = -127;
  };

  static Link make_link(PairedSensor s);
  void handle(const BleEvent& e, Millis now);
  void on_advert(const BleEvent& e, Millis now);
  void on_notify(Link& l, const BleEvent& e, Millis now);
  void update_found(const Heard& h);
  void run_radio(Millis now);
  void drop_link(Link& l, Millis now);
  Link* by_conn(int conn);
  Link* by_address(const BleAddress& a);
  bool attempt_running() const;
  void save();
  void changed() { ++revision_; }

  BleCentral& central_;
  Storage* storage_;
  RideEngine& engine_;
  std::vector<Link> links_;
  std::vector<Heard> heard_;  // every device heard while searching, newest last (bounded)
  std::vector<FoundSensor> found_;
  Source wheel_source_;
  Source crank_source_;
  bool searching_ = false;
  bool scan_active_ = false;  // the kind of scan last asked for
  Millis last_scan_cmd_ = -1000000;
  std::uint32_t revision_ = 0;
  std::vector<BleEvent> events_;
};

}  // namespace hog
