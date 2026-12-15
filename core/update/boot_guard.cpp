#include "core/update/boot_guard.hpp"

namespace hog {

BootDecision boot_guard_on_start(BootGuardMemory& mem, bool on_trial, bool power_on) {
  if (power_on || mem.magic != kBootGuardMagic) {
    mem.magic = kBootGuardMagic;
    mem.starts = 0;
  }
  if (!on_trial) {
    mem.starts = 0;
    return BootDecision::kNormal;
  }
  ++mem.starts;
  if (mem.starts > kMaxTrialStarts) {
    mem.starts = 0;
    return BootDecision::kRollBack;
  }
  return BootDecision::kTrial;
}

}  // namespace hog
