#include "tests/ride_fixtures.hpp"

#include <fstream>
#include <sstream>

#include "core/io/gpx.hpp"
#include "core/record/recorder.hpp"
#include "core/replay/replay.hpp"

namespace hog::test {

const std::vector<std::uint8_t>& recorded_ride() {
  static const std::vector<std::uint8_t> bytes = [] {
    std::ifstream in(std::string(HOG_FIXTURE_DIR) + "/synthetic_ride.gpx");
    std::stringstream ss;
    ss << in.rdbuf();
    MemStorage st;
    RideEngine e{UserProfile{}};
    Replay r{parse_gpx_track(ss.str())};
    Recorder rec{st, [] { return std::optional<std::int64_t>{}; }};
    e.start(0);
    for (int s = 0; s <= 1800; ++s) {
      const Millis t = s * 1000LL;
      r.advance_to(t, e);
      e.tick(t);
      rec.on_tick(e, t);
    }
    e.stop(1800000);
    const auto path = rec.finish(e, 1800000);
    return path ? *st.read(*path) : std::vector<std::uint8_t>{};
  }();
  return bytes;
}

}  // namespace hog::test
