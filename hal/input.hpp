#pragma once

#include <array>
#include <optional>

#include "core/ride/ride_timer.hpp"
#include "core/util/time.hpp"

namespace hog {

// Physical keys. Phase 4 maps GPIO or helper-chip key codes onto these.
enum class Key { kPower, kLap, kStart };
enum class Press { kShort, kLong };

struct ButtonEvent {
  Key key;
  Press press;
};

inline constexpr Millis kLongPressMs = 1000;
inline constexpr Millis kDebounceMs = 30;

// Turns key up/down edges into short and long presses. A long press fires once at 1000 ms
// while the key is still held; the release after it emits nothing. Presses under 30 ms are
// treated as bounce. Call poll() regularly so long presses fire without waiting for release.
class ButtonDecoder {
 public:
  std::optional<ButtonEvent> update(Key key, bool down, Millis now);
  std::optional<ButtonEvent> poll(Millis now);

 private:
  struct KeyState {
    bool down = false;
    bool long_fired = false;
    Millis down_at = 0;
  };
  std::array<KeyState, 3> keys_{};
};

enum class Action { kNone, kNextPage, kPrevPage, kStartPause, kLap, kStopRide, kHome, kPowerMenu };

// Key map for the ride screens. Power is only the power key: holding it asks to switch off.
// Pages change by swiping; the keys still do it for when touch is not available: Lap before a
// ride (previous page), holding Lap during one (next page). Before or after a ride holding Lap
// goes back to the home screen.
Action map_button(ButtonEvent e, RideTimer::State state);

}  // namespace hog
