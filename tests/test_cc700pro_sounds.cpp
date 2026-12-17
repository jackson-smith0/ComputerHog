#include <doctest/doctest.h>

#include <cstdio>
#include <cstring>
#include <set>
#include <string>

#include "platform/cc700pro/main/buzzer_sounds.hpp"

using namespace hog::cc700;

TEST_CASE("cc700 buzzer: payload is E2 01 XX 00 00 00 00 00 (opencc600 REVERSE_NOTES.md)") {
  const auto p = buzzer_payload(0x17);
  const std::array<std::uint8_t, 8> want{0xE2, 0x01, 0x17, 0x00, 0x00, 0x00, 0x00, 0x00};
  CHECK(p == want);
}

TEST_CASE("cc700 buzzer: the scan plays every sound 0x00 to 0x1B once, in order, labelled") {
  const auto steps = sound_scan_steps();
  REQUIRE(steps.size() > kLastSound + 1u);
  for (int i = 0; i <= kLastSound; ++i) {
    CHECK(steps[i].sound == i);
    REQUIRE(steps[i].label != nullptr);
    char want[16];
    std::snprintf(want, sizeof want, "sound 0x%02X", i);
    CHECK(std::strcmp(steps[i].label, want) == 0);
    // Room for the longest CC600 sound (0x12, 2.9 s).
    CHECK(steps[i].wait_ms >= 3000);
  }
}

TEST_CASE("cc700 buzzer: every scan test starts with a label and ends with a pause") {
  const auto steps = sound_scan_steps();
  std::set<std::string> labels;
  for (std::size_t i = kLastSound + 1u; i < steps.size(); ++i) {
    CHECK(steps[i].sound <= kLastSound);
    if (steps[i].label != nullptr) {
      CHECK(labels.insert(steps[i].label).second);  // each test named once
      // The step before a new test left a pause to listen in.
      CHECK(steps[i - 1].wait_ms >= 3000);
    }
  }
  CHECK(labels.size() == 7);  // tests A to G
  CHECK(steps.back().wait_ms >= 3000);
}

TEST_CASE("cc700 buzzer: Jackson's picks and a sound for every ride event") {
  using hog::Sound;
  CHECK(steps_for(Sound::kTurnAhead).front().sound == 0x02);
  CHECK(steps_for(Sound::kPause).front().sound == 0x0A);
  CHECK(steps_for(Sound::kResume).front().sound == 0x0A);
  const auto end = steps_for(Sound::kRideEnd);  // scan test F
  REQUIRE(end.size() == 3);
  for (const auto& st : end) CHECK(st.sound == 0x00);
  for (Sound s : {Sound::kTurnAhead, Sound::kTurnNow, Sound::kRouteAlert, Sound::kRouteFinished,
                  Sound::kPause, Sound::kResume, Sound::kRideEnd}) {
    const auto steps = steps_for(s);
    REQUIRE_FALSE(steps.empty());
    for (const auto& st : steps) {
      CHECK(st.sound <= kLastSound);
      CHECK(st.wait_ms >= 100);  // the next sound never cuts this one at once
    }
  }
}
