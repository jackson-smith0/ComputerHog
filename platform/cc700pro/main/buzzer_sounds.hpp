#pragma once

// The CC700 Pro's buzzer: a piezo behind the helper chip (the nRF), which plays one of its
// built-in sounds when sent the control frame E2 01 XX 00 00 00 00 00 (type 2, cmd 0x10).
// opencc600 found the command and measured the sounds 0x00 to 0x1B on a CC600 (its
// docs/REVERSE_NOTES.md); whether the CC700 Pro's helper chip plays the same ones is what the
// sound scan below is for. No ESP-IDF headers here, so it is unit tested on the host
// (tests/test_cc700pro_sounds.cpp).

#include <array>
#include <cstdint>
#include <vector>

#include "hal/buzzer.hpp"

namespace hog::cc700 {

// Control group of the buzzer frame: E2 <group> <sound> 00 00 00 00 00.
inline constexpr std::uint8_t kBuzzerGroup = 0x01;
// The sounds the helper chip acknowledges are 0x00 to 0x1B.
inline constexpr std::uint8_t kLastSound = 0x1B;

// The 8-byte payload that plays `sound`, as nrf_link_send_ctrl(NRF_TYPE_SET, kBuzzerGroup,
// sound, 0) builds it.
std::array<std::uint8_t, 8> buzzer_payload(std::uint8_t sound);

// One step of a sound sequence: play `sound`, then wait `wait_ms` before the next step.
// `label` is logged when the step plays (nullptr: nothing logged).
struct SoundStep {
  std::uint8_t sound;
  std::uint16_t wait_ms;
  const char* label;
};

// What each ride sound plays, picked by Jackson from the scan on his CC700 Pro (Dec 2026):
// 0x02 for a turn coming up, 0x0A for pause and resume, three quick 0x00 beeps for the end of
// a ride. Each sequence ends with a wait as long as its last sound, so a sound queued next never
// cuts it short.
std::vector<SoundStep> steps_for(Sound s);

// The sound scan of the HOG_TEST_SOUNDS build: every sound 0x00 to 0x1B on its own, 4 s apart,
// then short tests of what turn cues would need: cutting the long tone (0x12) short, two
// notes in a row (rising and falling), quick repeats, and a new sound sent while one plays.
std::vector<SoundStep> sound_scan_steps();

}  // namespace hog::cc700
