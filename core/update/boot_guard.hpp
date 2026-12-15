#pragma once

#include <cstdint>

namespace hog {

// Decides, as an update starts for the first times, whether to go back to the previous
// firmware. The bootloader marks a newly installed slot as on trial until the firmware confirms
// itself (a few seconds after its screens are up). A trial firmware that keeps resetting
// (crash, watchdog) before that is abandoned after kMaxTrialStarts starts.
//
// `starts` is kept in memory that survives a reset but not a power cut; `magic` tells whether
// it holds anything.
struct BootGuardMemory {
  std::uint32_t magic = 0;
  std::uint32_t starts = 0;
};

inline constexpr std::uint32_t kBootGuardMagic = 0x484F4731;  // "HOG1"
inline constexpr std::uint32_t kMaxTrialStarts = 3;

enum class BootDecision { kNormal, kTrial, kRollBack };

// Call first thing at start. `on_trial`: the running slot is not confirmed yet.
// `power_on`: this start follows a power on, not a reset, so `mem` holds garbage.
BootDecision boot_guard_on_start(BootGuardMemory& mem, bool on_trial, bool power_on);

}  // namespace hog
