#pragma once

namespace hog {

// What a sound means. Each device decides how it sounds (the CC700 Pro picks one of its
// buzzer's built-in sounds, platform/cc700pro/main/buzzer_sounds.cpp).
enum class Sound {
  kTurnAhead,      // a turn comes within 250 m
  kTurnNow,        // the turn is 30 m away
  kRouteAlert,     // off course or riding the route the wrong way
  kRouteFinished,  // the end of the route
  kPause,          // the ride paused, by hand or auto-pause
  kResume,         // the ride runs again
  kRideEnd,        // the ride was saved or discarded
};

inline const char* sound_name(Sound s) {
  switch (s) {
    case Sound::kTurnAhead: return "turn ahead";
    case Sound::kTurnNow: return "turn now";
    case Sound::kRouteAlert: return "route alert";
    case Sound::kRouteFinished: return "route finished";
    case Sound::kPause: return "pause";
    case Sound::kResume: return "resume";
    case Sound::kRideEnd: return "ride end";
  }
  return "?";
}

// The device's beeper. The simulator prints, tests record.
class Buzzer {
 public:
  virtual ~Buzzer() = default;
  virtual void play(Sound s) = 0;
};

}  // namespace hog
