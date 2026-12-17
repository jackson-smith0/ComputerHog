#include "platform/cc700pro/main/buzzer_sounds.hpp"

namespace hog::cc700 {

std::array<std::uint8_t, 8> buzzer_payload(std::uint8_t sound) {
  return {0xE2, kBuzzerGroup, sound, 0x00, 0x00, 0x00, 0x00, 0x00};
}

std::vector<SoundStep> steps_for(Sound s) {
  switch (s) {
    case Sound::kTurnAhead: return {{0x02, 450, nullptr}};  // "ti-dou-di", 350 ms
    case Sound::kTurnNow: return {{0x00, 150, nullptr}, {0x00, 150, nullptr}};  // two quick beeps
    case Sound::kRouteAlert: return {{0x05, 650, nullptr}};      // four high beeps, 530 ms
    case Sound::kRouteFinished: return {{0x03, 550, nullptr}};   // short melody, 460 ms
    case Sound::kPause:
    case Sound::kResume: return {{0x0A, 200, nullptr}};          // one 4 kHz beep, 110 ms
    case Sound::kRideEnd:                                         // three quick beeps (scan test F)
      return {{0x00, 150, nullptr}, {0x00, 150, nullptr}, {0x00, 150, nullptr}};
  }
  return {};
}

std::vector<SoundStep> sound_scan_steps() {
  // Long enough for the longest sound measured on the CC600 (0x12, 2.9 s) and a pause to
  // write down what was heard.
  constexpr std::uint16_t kGap = 4000;
  static const char* const kSoundLabels[kLastSound + 1] = {
      "sound 0x00", "sound 0x01", "sound 0x02", "sound 0x03", "sound 0x04", "sound 0x05", "sound 0x06",
      "sound 0x07", "sound 0x08", "sound 0x09", "sound 0x0A", "sound 0x0B", "sound 0x0C", "sound 0x0D",
      "sound 0x0E", "sound 0x0F", "sound 0x10", "sound 0x11", "sound 0x12", "sound 0x13", "sound 0x14",
      "sound 0x15", "sound 0x16", "sound 0x17", "sound 0x18", "sound 0x19", "sound 0x1A", "sound 0x1B",
  };
  std::vector<SoundStep> s;
  for (int i = 0; i <= kLastSound; ++i) {
    s.push_back({static_cast<std::uint8_t>(i), kGap, kSoundLabels[i]});
  }
  // Can the long 4 kHz tone be stopped at a chosen moment? Then we can make beeps of any length.
  s.push_back({0x12, 500, "test A: long tone, stopped by 0x13 after 0.5 s"});
  s.push_back({0x13, kGap, nullptr});
  s.push_back({0x12, 500, "test B: long tone, stopped by 0x18 after 0.5 s"});
  s.push_back({0x18, kGap, nullptr});
  s.push_back({0x12, 500, "test C: long tone, stopped by 0x19 after 0.5 s"});
  s.push_back({0x19, kGap, nullptr});
  // Two single notes back to back: rising (low 2.5 kHz, then 4 kHz) and falling.
  s.push_back({0x15, 200, "test D: two notes rising (low, high)"});
  s.push_back({0x0A, kGap, nullptr});
  s.push_back({0x0A, 200, "test E: two notes falling (high, low)"});
  s.push_back({0x15, kGap, nullptr});
  // Three short beeps 150 ms apart: all three heard, or do they run together?
  s.push_back({0x00, 150, "test F: three quick beeps"});
  s.push_back({0x00, 150, nullptr});
  s.push_back({0x00, kGap, nullptr});
  // A long beep (0x0D, 0.4 s) with a low beep sent 0.1 s in: cut short, or played after it?
  s.push_back({0x0D, 100, "test G: long beep interrupted by a low beep"});
  s.push_back({0x15, kGap, nullptr});
  return s;
}

}  // namespace hog::cc700
