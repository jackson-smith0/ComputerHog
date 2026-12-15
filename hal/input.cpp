#include "hal/input.hpp"

#include <cstddef>

namespace hog {

std::optional<ButtonEvent> ButtonDecoder::update(Key key, bool down, Millis now) {
  KeyState& k = keys_[static_cast<std::size_t>(key)];
  if (down) {
    if (!k.down) {
      k.down = true;
      k.long_fired = false;
      k.down_at = now;
    }
    return poll(now);
  }
  if (!k.down) return std::nullopt;
  k.down = false;
  if (k.long_fired) return std::nullopt;
  const Millis held = now - k.down_at;
  if (held >= kLongPressMs) return ButtonEvent{key, Press::kLong};
  if (held < kDebounceMs) return std::nullopt;
  return ButtonEvent{key, Press::kShort};
}

std::optional<ButtonEvent> ButtonDecoder::poll(Millis now) {
  for (std::size_t i = 0; i < keys_.size(); ++i) {
    KeyState& k = keys_[i];
    if (k.down && !k.long_fired && now - k.down_at >= kLongPressMs) {
      k.long_fired = true;
      return ButtonEvent{static_cast<Key>(i), Press::kLong};
    }
  }
  return std::nullopt;
}

Action map_button(ButtonEvent e, RideTimer::State state) {
  using S = RideTimer::State;
  const bool in_ride = state == S::kRunning || state == S::kAutoPaused || state == S::kPaused;
  switch (e.key) {
    case Key::kPower:
      return e.press == Press::kShort ? Action::kNone : Action::kPowerMenu;
    case Key::kLap:
      if (e.press == Press::kLong) return in_ride ? Action::kNextPage : Action::kHome;
      return in_ride ? Action::kLap : Action::kPrevPage;
    case Key::kStart:
      if (e.press == Press::kShort) return Action::kStartPause;
      return state == S::kIdle ? Action::kNone : Action::kStopRide;
  }
  return Action::kNone;
}

}  // namespace hog
