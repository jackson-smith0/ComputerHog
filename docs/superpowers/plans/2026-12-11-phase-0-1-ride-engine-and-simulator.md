# Phase 0 and 1: Foundation, Ride Engine and Simulator Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A host-built ride engine that turns GPS and sensor input into live cycling metrics, and a desktop simulator that replays a ride through those metrics into the real LVGL ride screens and can save PNG screenshots.

**Architecture:** `core/` is portable C++20 with no ESP-IDF or LVGL dependency, tested with doctest on the host. `ui/` is LVGL 9 code that reads a `RideSnapshot` and never computes metrics itself. `platform/sim/` provides an SDL window (interactive) and a headless framebuffer (screenshots) around the same `ui::App`. The device port in Phase 4 adds `platform/cc700pro/` against the same `hal/` and `ui/`.

**Tech Stack:** CMake 3.24+, Ninja, GCC 13 / Clang, C++20, doctest 2.5.3, tinyxml2 11.0.0, LVGL 9.6.0, SDL2 2.30, stb_image_write (stb commit `6b5799bae8a1fe3792691ef4b72ae26434c3e799`), lv_font_conv 1.5.3 (npm), Python 3 with fontTools.

**Spec:** `docs/superpowers/specs/2026-12-11-computerhog-design.md`

## Global Constraints

- All project code is in namespace `hog` (sub-namespaces `hog::ui`, `hog::sim`).
- C++20. Project targets compile with `-Wall -Wextra -Wpedantic -Werror -fno-exceptions -fno-rtti`, because ESP-IDF builds without exceptions or RTTI by default. Third-party targets are exempt from `-Werror`.
- `core/` and `hal/` must not include any LVGL, SDL or ESP-IDF header. `ui/` must not include SDL or ESP-IDF headers.
- Time inside the engine is `hog::Millis` (`int64_t` monotonic milliseconds). Wall clock is only carried as `utc_s` on GNSS fixes.
- Missing data is `std::optional` empty, displayed as `--`. Never display a fake zero for a sensor that is absent or stale.
- A sensor value older than 3000 ms is stale (`kStaleMs = 3000`).
- Earth radius for all distance math: `6371008.8` m.
- Screen is 240x320 portrait, RGB565 (`LV_COLOR_DEPTH 16`). The status bar is 20 px tall; the page area is 240x300.
- Repo license stays MIT through these phases. Only MIT, zlib, public domain and OFL third-party code is allowed.
- User-facing copy: no em dashes. Units: metric default, imperial supported everywhere a value is formatted.
- Commit messages end with the session's attribution lines.

## Review Focus

1. **GPS glitches and loss of fix** (tunnels, tree cover, a single fix kilometres away): distance must not jump, speed falls back to the wheel sensor or shows `--`. Pinned in Task 4.
2. **Sensor dropout mid-ride** (HR strap loses contact, power meter sleeps): the field shows `--` after 3 s, averages neither drop to zero nor freeze the last value into the average. Pinned in Tasks 5 and 7.
3. **Counter rollover in Bluetooth sensors** (CSC and power event times wrap every 64 s, crank count wraps at 65535): no spike speed or cadence at the wrap. Pinned in Task 6.
4. **Very long rides** (10+ hours, 200+ km): time shows `10:04:12`, distance switches to one decimal at 100 km, NP and kJ accumulators do not overflow or lose precision. Pinned in Tasks 5 and 8.
5. **Button and pause interplay** (Start pressed before a GPS fix, manual pause while stopped, riding away while manually paused): a manual pause is never auto-resumed, and Start before a fix still starts the timer. Pinned in Task 3.

---

## File Structure

```
CMakeLists.txt                     top level: options HOG_BUILD_TESTS (ON), HOG_BUILD_SIM (ON)
cmake/warnings.cmake               hog_set_warnings(target)
cmake/deps.cmake                   FetchContent pins (doctest, tinyxml2, lvgl, stb)
core/CMakeLists.txt                static lib hog_core
core/util/time.hpp                 Millis, kStaleMs
core/util/geo.hpp/.cpp             LatLon, haversine_m, initial_bearing_deg, offset_north_m
core/ride/inputs.hpp               GnssFix, BaroSample, HeartRateSample, PowerSample, SpeedSample, CadenceSample
core/ride/profile.hpp              Units, UserProfile, AutoPauseConfig
core/ride/ride_timer.hpp/.cpp      RideTimer state machine (manual + auto pause, moving time)
core/ride/distance.hpp/.cpp        DistanceTracker (wheel preferred, GNSS fallback, glitch rejection)
core/ride/elevation.hpp/.cpp       ElevationTracker (baro or GNSS, smoothing, ascent/descent, grade)
core/ride/stats.hpp/.cpp           PowerStats, HeartRateStats, CadenceStats, zone_index
core/ride/snapshot.hpp             RideSnapshot
core/ride/ride_engine.hpp/.cpp     RideEngine facade
core/ride/fields.hpp/.cpp          FieldId, FormattedField, format_field
core/sensors/ble_parsers.hpp/.cpp  parse_heart_rate, CscDecoder, PowerDecoder, parse_battery_level
core/io/gpx.hpp/.cpp               TrackPoint, parse_gpx_track, parse_iso8601_utc
core/replay/replay.hpp/.cpp        Replay (track points to engine inputs)
hal/input.hpp/.cpp                 Key, Press, ButtonEvent, ButtonDecoder, Action, map_button
ui/CMakeLists.txt                  static lib hog_ui (links lvgl, hog_core)
ui/lv_conf.h                       shared LVGL config
ui/layout.hpp/.cpp                 PageLayout, default_pages, CellRect, compute_cells, choose_numeral_size (pure, no LVGL)
ui/fonts/fonts.hpp                 extern declarations of generated fonts
ui/fonts/*.c                       generated, committed
ui/fonts/OFL.txt                   Barlow license
ui/theme.hpp/.cpp                  ThemeMode, Palette, palette(), zone colors
ui/field_view.hpp/.cpp             FieldView widget
ui/status_bar.hpp/.cpp             StatusBar widget
ui/ride_screen.hpp/.cpp            RideScreen: pages, page dots, state chip
ui/app.hpp/.cpp                    App: owns screens, maps ButtonEvent to actions
platform/sim/CMakeLists.txt        executable hog_sim (links SDL2, hog_ui)
platform/sim/main.cpp              CLI parsing, interactive or headless mode
platform/sim/headless.hpp/.cpp     framebuffer display + PNG writer
platform/sim/sdl_input.hpp/.cpp    SDL keys to hal::Key
tests/CMakeLists.txt               hog_tests executable, one doctest main
tests/test_*.cpp                   one file per unit
tests/fixtures/synthetic_ride.gpx  generated, committed
tools/fixtures/make_synthetic_ride.py
tools/fonts/build_fonts.sh, tools/fonts/freeze_tnum.py
.github/workflows/ci.yml
.gitignore, .clang-format, README.md
```

`hal/input.*` lives in `hal/` and is compiled into `hog_core` (it is pure logic with no hardware dependency); the remaining HAL interfaces (Display, Gnss, BleCentral, Baro, Storage, Power) are added in Phase 4 when the first real implementation needs them.

---

### Task 1: Build skeleton, test runner and CI

**Files:**
- Create: `CMakeLists.txt`, `cmake/warnings.cmake`, `cmake/deps.cmake`, `core/CMakeLists.txt`, `core/util/time.hpp`, `tests/CMakeLists.txt`, `tests/test_main.cpp`, `tests/test_smoke.cpp`, `.github/workflows/ci.yml`, `.gitignore`, `.clang-format`
- Modify: `README.md`
- Commit also: `docs/superpowers/specs/2026-12-11-computerhog-design.md`, this plan

**Interfaces:**
- Produces: CMake target `hog_core` (static library, include root = repo root, so includes read `#include "core/util/time.hpp"`); function `hog_set_warnings(<target>)`; test executable `hog_tests` registered with CTest via `doctest_discover_tests` or a single `add_test(NAME hog_tests ...)`.
- Produces: `namespace hog { using Millis = std::int64_t; inline constexpr Millis kStaleMs = 3000; }` in `core/util/time.hpp`.

- [ ] **Step 1: Write the smoke test** `tests/test_smoke.cpp`:

```cpp
#include <doctest/doctest.h>
#include "core/util/time.hpp"
TEST_CASE("stale threshold is three seconds") { CHECK(hog::kStaleMs == 3000); }
```
`tests/test_main.cpp` holds only `#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN` and the include.

- [ ] **Step 2: Write the CMake files.** `cmake/deps.cmake` declares with `FetchContent_Declare(... GIT_TAG ... GIT_SHALLOW TRUE)`: doctest `v2.5.3`, tinyxml2 `11.0.0`, lvgl `v9.6.0`, stb `6b5799bae8a1fe3792691ef4b72ae26434c3e799` (not shallow, since it is a commit). Only doctest is made available in this task; the others are made available by the task that first needs them. Top level sets `CMAKE_CXX_STANDARD 20`, `CMAKE_EXPORT_COMPILE_COMMANDS ON`, options `HOG_BUILD_TESTS` and `HOG_BUILD_SIM` (both default ON; `HOG_BUILD_SIM` is skipped with a message if `find_package(SDL2)` fails). In this task `hog_core` is an `INTERFACE` library that only exposes the repo root as include directory; Task 2 turns it into a `STATIC` library when the first `.cpp` arrives.

- [ ] **Step 3: Configure, build and run**

Run: `cmake -S . -B build -G Ninja && cmake --build build && ctest --test-dir build --output-on-failure`
Expected: `100% tests passed, 0 tests failed out of 1`

- [ ] **Step 4: Add CI.** `.github/workflows/ci.yml`, job `host` on `ubuntu-24.04`: checkout, `sudo apt-get install -y ninja-build libsdl2-dev`, the three commands from Step 3. Trigger on push and pull_request. `.gitignore` covers `build*/`, `.cache/`, `tools/fonts/.cache/`, `out/`. `.clang-format`: `BasedOnStyle: Google`, `ColumnLimit: 100`.

- [ ] **Step 5: Update README.md** with one paragraph on what ComputerHog is (custom firmware for the Geoid CC700 Pro), a link to the design doc, and the build and test commands from Step 3.

- [ ] **Step 6: Commit**

```bash
git add -A && git commit -m "build: CMake skeleton, doctest runner, CI, design doc and phase 0-1 plan"
```

---

### Task 2: Geo math

**Files:**
- Create: `core/util/geo.hpp`, `core/util/geo.cpp`, `tests/test_geo.cpp`
- Modify: `core/CMakeLists.txt` (make `hog_core` STATIC with `geo.cpp`; call `hog_set_warnings`)

**Interfaces:**
- Produces:
  - `struct LatLon { double lat_deg; double lon_deg; };`
  - `inline constexpr double kEarthRadiusM = 6371008.8;`
  - `double haversine_m(LatLon a, LatLon b);`
  - `double initial_bearing_deg(LatLon a, LatLon b);` result in `[0, 360)`
  - `LatLon offset_north_m(LatLon p, double meters);` moves along the meridian (used by fixtures and tests)

- [ ] **Step 1: Write the failing tests**

```cpp
TEST_CASE("one degree of latitude") {
  CHECK(hog::haversine_m({0, 0}, {1, 0}) == doctest::Approx(111195.08).epsilon(1e-6));
}
TEST_CASE("offset north round trips") {
  hog::LatLon p{45.0, 7.0};
  CHECK(hog::haversine_m(p, hog::offset_north_m(p, 1234.5)) == doctest::Approx(1234.5).epsilon(1e-9));
}
TEST_CASE("bearings") {
  CHECK(hog::initial_bearing_deg({0, 0}, {1, 0}) == doctest::Approx(0.0));
  CHECK(hog::initial_bearing_deg({0, 0}, {0, 1}) == doctest::Approx(90.0));
  CHECK(hog::initial_bearing_deg({0, 0}, {-1, 0}) == doctest::Approx(180.0));
  CHECK(hog::initial_bearing_deg({0, 1}, {0, 0}) == doctest::Approx(270.0));
}
TEST_CASE("identical points") { CHECK(hog::haversine_m({10, 10}, {10, 10}) == 0.0); }
```

- [ ] **Step 2: Run, expect a compile failure** (`geo.hpp` not found): `cmake --build build`
- [ ] **Step 3: Implement** the three functions with the standard haversine and forward-azimuth formulas.
- [ ] **Step 4: Run** `cmake --build build && ctest --test-dir build --output-on-failure`. Expected: all pass.
- [ ] **Step 5: Commit** `feat(core): geo math`

---

### Task 3: Ride timer with auto-pause

**Files:**
- Create: `core/ride/profile.hpp`, `core/ride/ride_timer.hpp`, `core/ride/ride_timer.cpp`, `tests/test_ride_timer.cpp`

**Interfaces:**
- Produces in `profile.hpp`:
  - `enum class Units { kMetric, kImperial };`
  - `struct AutoPauseConfig { bool enabled = true; float pause_below_mps = 1.0f; float resume_above_mps = 1.5f; Millis pause_delay_ms = 3000; };`
  - `struct UserProfile { float ftp_w = 250; int max_hr = 190; float wheel_circumference_m = 2.105f; Units units = Units::kMetric; AutoPauseConfig auto_pause{}; std::array<int, 4> hr_zone_upper_pct{60, 70, 80, 90}; std::array<int, 6> power_zone_upper_pct{55, 75, 90, 105, 120, 150}; };`
- Produces `class RideTimer` in `ride_timer.hpp`:
  - `enum class State { kIdle, kRunning, kAutoPaused, kPaused, kStopped };`
  - `explicit RideTimer(AutoPauseConfig cfg);`
  - `void start(Millis now);` Idle to Running. No effect in other states.
  - `void pause(Millis now);` Running or AutoPaused to Paused.
  - `void resume(Millis now);` Paused to Running.
  - `void stop(Millis now);` any non-Idle state to Stopped.
  - `void update(Millis now, std::optional<float> speed_mps);` drives auto-pause. Empty speed counts as "unknown" and never triggers auto-pause.
  - `State state() const; Millis elapsed_ms(Millis now) const; Millis moving_ms(Millis now) const; bool is_recording() const;` (`is_recording` is true only in kRunning)

Rules: elapsed time runs from `start` to `stop`, including all pauses. Moving time accrues only in kRunning. When auto-pause triggers after speed has been below `pause_below_mps` for `pause_delay_ms`, moving time is backdated to the moment speed first dropped below the threshold. Auto-resume from kAutoPaused happens on the first update with speed at or above `resume_above_mps`. kPaused (manual) is never left by `update`.

- [ ] **Step 1: Write the failing tests** (helper: `RideTimer t{AutoPauseConfig{}};`)

```cpp
TEST_CASE("elapsed and moving equal while riding") {
  RideTimer t{{}}; t.start(0);
  for (Millis ms = 0; ms <= 10000; ms += 1000) t.update(ms, 8.0f);
  CHECK(t.elapsed_ms(10000) == 10000); CHECK(t.moving_ms(10000) == 10000);
}
TEST_CASE("auto pause backdates moving time and resumes") {
  RideTimer t{{}}; t.start(0);
  t.update(0, 8.0f); t.update(5000, 8.0f);
  for (Millis ms = 6000; ms <= 20000; ms += 1000) t.update(ms, 0.0f);
  CHECK(t.state() == RideTimer::State::kAutoPaused);
  CHECK(t.moving_ms(20000) == 6000);           // speed first read 0 at 6000
  t.update(21000, 2.0f);
  CHECK(t.state() == RideTimer::State::kRunning);
  CHECK(t.moving_ms(25000) == 10000);
  CHECK(t.elapsed_ms(25000) == 25000);
}
TEST_CASE("manual pause is not auto resumed") {
  RideTimer t{{}}; t.start(0); t.update(1000, 8.0f); t.pause(2000);
  t.update(3000, 9.0f);
  CHECK(t.state() == RideTimer::State::kPaused);
  CHECK(t.moving_ms(10000) == 2000);
}
TEST_CASE("start before any speed is known") {
  RideTimer t{{}}; t.start(0);
  t.update(5000, std::nullopt);
  CHECK(t.state() == RideTimer::State::kRunning);
  CHECK(t.moving_ms(5000) == 5000);
}
TEST_CASE("double start and stop are idempotent") {
  RideTimer t{{}}; t.start(0); t.start(500); t.stop(1000); t.stop(2000);
  CHECK(t.elapsed_ms(5000) == 1000);
  CHECK(t.state() == RideTimer::State::kStopped);
}
TEST_CASE("auto pause disabled") {
  AutoPauseConfig c; c.enabled = false; RideTimer t{c}; t.start(0);
  for (Millis ms = 0; ms <= 10000; ms += 1000) t.update(ms, 0.0f);
  CHECK(t.state() == RideTimer::State::kRunning);
}
```

- [ ] **Step 2: Run, expect failure.**
- [ ] **Step 3: Implement `RideTimer`.** Track `moving_accum_ms_`, `segment_start_ms_` (start of current kRunning segment), and `below_since_ms_` (optional).
- [ ] **Step 4: Run, expect pass.**
- [ ] **Step 5: Commit** `feat(core): ride timer with auto-pause`

---

### Task 4: Distance and speed

**Files:**
- Create: `core/ride/inputs.hpp`, `core/ride/distance.hpp`, `core/ride/distance.cpp`, `tests/test_distance.cpp`

**Interfaces:**
- Produces in `inputs.hpp` (all fields plain, defaults zero or empty):
  - `struct GnssFix { Millis t; bool valid; LatLon pos; std::optional<float> alt_m; std::optional<float> speed_mps; std::optional<float> course_deg; float hdop = 99.f; int sats = 0; std::optional<std::int64_t> utc_s; };`
  - `struct BaroSample { Millis t; float pressure_pa; std::optional<float> temp_c; };`
  - `struct HeartRateSample { Millis t; int bpm; };`
  - `struct PowerSample { Millis t; int watts; std::optional<float> cadence_rpm; };`
  - `struct SpeedSample { Millis t; float speed_mps; float distance_delta_m; };` (from a wheel sensor)
  - `struct CadenceSample { Millis t; float rpm; };`
- Produces `class DistanceTracker`:
  - `void on_gnss(const GnssFix& fix, bool recording);`
  - `void on_wheel(const SpeedSample& s, bool recording);`
  - `std::optional<float> speed_mps(Millis now) const;` wheel speed if a wheel sample is newer than `kStaleMs`, else GNSS speed if a valid fix is newer than `kStaleMs`, else empty
  - `double distance_m() const; float max_speed_mps() const;`

Rules: a valid GNSS fix is one with `valid == true` and `hdop <= 5.0`. GNSS distance adds `haversine_m(prev, cur)` between consecutive valid fixes, only while `recording`, only if no wheel sample is fresh, and only if the implied speed `d / dt` is at most 35 m/s; a rejected fix does not become `prev`, but after 5 consecutive rejections the next fix is accepted as the new `prev` without adding distance (re-anchor after a real jump such as a train). If the fix carries no `speed_mps`, GNSS speed is the implied speed of the last accepted segment. Wheel distance adds `distance_delta_m` while `recording`. Max speed updates only while recording.

- [ ] **Step 1: Write the failing tests** (build fixes with `offset_north_m` at 1 s spacing)

```cpp
TEST_CASE("gnss distance along a straight line") // 100 fixes at 8 m/s => 792 m (99 segments), Approx epsilon 1e-6
TEST_CASE("single glitch fix 2 km away is ignored") // insert one fix offset 2000 m mid-ride; total stays 99 * 8 m
TEST_CASE("re-anchors after five rejected fixes") // jump 5 km then stay there: after 6th fix distance continues from new place without adding the jump
TEST_CASE("invalid and poor hdop fixes add nothing") // valid=false or hdop=8 fixes in the middle: no distance, no jump afterwards
TEST_CASE("wheel sensor wins while fresh") // wheel samples 9 m/s plus gnss fixes: speed_mps == 9, distance from wheel only
TEST_CASE("falls back to gnss after wheel goes stale") // last wheel at t=10000; speed_mps(13001) comes from gnss
TEST_CASE("no data gives empty speed") // CHECK_FALSE(tracker.speed_mps(5000).has_value())
TEST_CASE("not recording accumulates nothing but still reports speed")
```
Write each body with exact `CHECK` values as noted in the comments.

- [ ] **Step 2: Run, expect failure.**
- [ ] **Step 3: Implement `DistanceTracker`.** Accumulate in `double`.
- [ ] **Step 4: Run, expect pass.**
- [ ] **Step 5: Commit** `feat(core): distance and speed tracking with glitch rejection`

---

### Task 5: Elevation, grade, power, heart rate and cadence statistics

**Files:**
- Create: `core/ride/elevation.hpp/.cpp`, `core/ride/stats.hpp/.cpp`, `tests/test_elevation.cpp`, `tests/test_stats.cpp`

**Interfaces:**
- Produces `class ElevationTracker`:
  - `void on_gnss(const GnssFix& fix);` `void on_baro(const BaroSample& s);`
  - `void on_distance(double distance_m, bool recording);` called once per engine tick with the current total distance
  - `std::optional<float> altitude_m() const; float ascent_m() const; float descent_m() const; std::optional<float> grade_pct() const;`
  - `static float pressure_to_altitude_m(float pressure_pa, float sea_level_pa);`  standard formula `44330 * (1 - (p / p0)^(1/5.255))`
- Produces in `stats.hpp`:
  - `class PowerStats { void add_second(std::optional<int> watts, bool recording); std::optional<int> avg_3s() const; std::optional<int> avg_10s() const; std::optional<int> average() const; std::optional<int> maximum() const; std::optional<int> normalized() const; std::optional<float> intensity_factor(float ftp) const; std::optional<float> tss(float ftp) const; double kilojoules() const; };`
  - `class HeartRateStats { void add_second(std::optional<int> bpm, bool recording); std::optional<int> average() const; std::optional<int> maximum() const; };`
  - `class CadenceStats { void add_second(std::optional<float> rpm, bool recording); std::optional<int> average() const; };`
  - `int zone_index(int value, int reference, std::span<const int> upper_pct);` returns 0-based zone: first i where `value * 100 < reference * upper_pct[i]`, else `upper_pct.size()`

Elevation rules: source is barometer when a `BaroSample` arrived in the last `kStaleMs`, else GNSS `alt_m` from valid fixes. Barometer calibration: `sea_level_pa` defaults to 101325 and is recalibrated once from the mean of the first 10 valid fixes with `hdop <= 2.0` that carry `alt_m`, so baro altitude matches GPS altitude at that moment. Smoothing: exponential moving average with alpha 0.2 per sample. Ascent and descent use a 2.0 m hysteresis anchor on the smoothed altitude and accumulate only while `recording`. Grade is `(alt_now - alt_at(d - 50)) / 50 * 100` using a ring of (distance, altitude) pairs recorded by `on_distance`; empty until at least 50 m of history exist; clamped to [-30, 30].

Stats rules: windows are in seconds of `add_second` calls made while `recording`. An empty sample (sensor stale) is skipped entirely: it neither counts as zero nor enters any window. A present zero (coasting) counts. `avg_3s`/`avg_10s` average the most recent 3 or 10 present samples and are empty when the latest call had no sample. NP needs at least 30 present samples: 30-sample rolling mean, raise each rolling mean to the 4th power, mean of those, 4th root. IF = NP / FTP. TSS = `seconds * NP * IF / (FTP * 3600) * 100` where seconds = present-sample count. kJ = sum of watts / 1000. Cadence average excludes zeros. All accumulators are `double` or `int64_t`.

- [ ] **Step 1: Write the failing tests**

```cpp
TEST_CASE("constant 200 W gives NP 200, IF 0.8, TSS 64 per hour at FTP 250") {
  PowerStats p; for (int i = 0; i < 3600; ++i) p.add_second(200, true);
  CHECK(*p.normalized() == 200); CHECK(*p.intensity_factor(250) == doctest::Approx(0.8f));
  CHECK(*p.tss(250) == doctest::Approx(64.0f)); CHECK(p.kilojoules() == doctest::Approx(720.0));
}
TEST_CASE("NP exceeds average for variable power") // 30 s at 400 W / 30 s at 0 W alternating for 20 min: average 200, NP greater than 250
TEST_CASE("dropouts are skipped, coasting zeros count") // 10 x 300, 5 x nullopt, 10 x 0: average 150; avg_3s() empty right after a nullopt
TEST_CASE("NP empty before 30 samples")
TEST_CASE("long ride does not lose precision") // 36000 seconds at 250 W: kilojoules == 9000 exactly, NP == 250
TEST_CASE("hr average and max ignore stale seconds")
TEST_CASE("cadence average excludes zeros") // 90, 0, 90, 0 -> 90
TEST_CASE("zone_index") // HR 150 of max 190 with {60,70,80,90} -> 2 (150*100=15000 < 190*80=15200); 100 -> 0; 185 -> 4
TEST_CASE("ascent with hysteresis ignores 1 m noise") // GNSS alt alternating 100/101 for 200 s: ascent 0
TEST_CASE("steady climb") // 120 m gain at 0.2 m/s over 600 s recording: ascent within 115..121
TEST_CASE("barometer calibrated to gps") // 10 good fixes at alt 250 m, then baro samples at a pressure: altitude_m within 1 m of 250
TEST_CASE("grade over 50 m") // distance grows 5 m per tick, alt grows 0.2 m per tick => grade 4.0 within 0.3
TEST_CASE("grade empty before 50 m of history")
```
Write each body with the exact values given in its comment.

- [ ] **Step 2: Run, expect failure.**
- [ ] **Step 3: Implement both files.**
- [ ] **Step 4: Run, expect pass.**
- [ ] **Step 5: Commit** `feat(core): elevation, grade and ride statistics`

---

### Task 6: Bluetooth sensor parsers

**Files:**
- Create: `core/sensors/ble_parsers.hpp/.cpp`, `tests/test_ble_parsers.cpp`

**Interfaces:**
- Produces:
  - `struct HeartRateMeasurement { int bpm; std::optional<bool> contact; std::vector<float> rr_s; };`
  - `std::optional<HeartRateMeasurement> parse_heart_rate(std::span<const std::uint8_t> data);` (characteristic 0x2A37: flags bit0 uint16 bpm, bits1-2 contact, bit3 energy expended uint16 skipped, bit4 RR intervals in 1/1024 s)
  - `struct CscReading { std::optional<float> speed_mps; float distance_delta_m = 0; std::optional<float> cadence_rpm; };`
  - `class CscDecoder { public: std::optional<CscReading> feed(std::span<const std::uint8_t> data, Millis now, float wheel_circumference_m); };` (0x2A5B: flags bit0 wheel data uint32 revs + uint16 time, bit1 crank data uint16 revs + uint16 time; time unit 1/1024 s)
  - `struct PowerReading { int watts; std::optional<float> cadence_rpm; };`
  - `class PowerDecoder { public: std::optional<PowerReading> feed(std::span<const std::uint8_t> data, Millis now); };` (0x2A63: uint16 flags, sint16 power, then in order: bit0 pedal balance uint8, bit2 accumulated torque uint16, bit4 wheel revs uint32 + uint16 time (1/2048 s), bit5 crank revs uint16 + uint16 time (1/1024 s))
  - `std::optional<int> parse_battery_level(std::span<const std::uint8_t> data);` (0x2A19, value 0-100)

Rules for revolution data: the first packet only primes state (speed and cadence empty, distance 0). Deltas use unsigned wraparound arithmetic of the field width. If revs increased and the event time advanced, value = revs per time. If neither changed and the last change was more than 3000 ms of `now` ago, report 0 (stopped); if neither changed within 3000 ms, repeat the last value. A computed cadence above 250 rpm or speed above 35 m/s is discarded (empty) without updating state. Truncated packets return `std::nullopt`.

- [ ] **Step 1: Write the failing tests**

```cpp
TEST_CASE("heart rate uint8 and uint16") {
  std::array<uint8_t, 2> a{0x00, 72}; CHECK(parse_heart_rate(a)->bpm == 72);
  std::array<uint8_t, 3> b{0x01, 0x2C, 0x01}; CHECK(parse_heart_rate(b)->bpm == 300);
}
TEST_CASE("heart rate with rr intervals") // flags 0x10, bpm 60, rr 1024 => rr_s == {1.0f}
TEST_CASE("truncated packets are rejected") // {} and {0x01, 0x2C}
TEST_CASE("csc wheel speed") // revs 100 @ t=0, revs 104 @ t=1024 (1 s), circumference 2.105 => speed 8.42, distance 8.42
TEST_CASE("csc wheel time rollover") // t=65000 -> t=(65000+1024)&0xFFFF, revs +4 => speed 8.42, not negative or huge
TEST_CASE("csc crank cadence and rollover") // crank 65534 @ 0 -> 0 @ 1024 (2 revs in 1 s) => 120 rpm
TEST_CASE("csc stopped after 3 s without new events") // same packet repeated at now=4100 => speed 0
TEST_CASE("csc absurd values are discarded") // 50 revs in 1 s => speed empty
TEST_CASE("power with crank data") // flags 0x0020, power 250, crank revs 10 @ 0 then 11 @ 683 => cadence ~89.9 (60*1024/683), watts 250
TEST_CASE("power with balance and torque fields before crank data") // flags 0x0025: verifies field order offsets
TEST_CASE("negative power is clamped to zero")
TEST_CASE("battery level") // {87} => 87; {150} => nullopt
```
Write each body with exact byte arrays and the values in its comment.

- [ ] **Step 2: Run, expect failure.**
- [ ] **Step 3: Implement** with a small little-endian reader over the span.
- [ ] **Step 4: Run, expect pass.**
- [ ] **Step 5: Commit** `feat(core): BLE heart rate, CSC, cycling power and battery parsers`

---

### Task 7: Ride engine and snapshot

**Files:**
- Create: `core/ride/snapshot.hpp`, `core/ride/ride_engine.hpp/.cpp`, `tests/test_ride_engine.cpp`

**Interfaces:**
- Consumes: `RideTimer`, `DistanceTracker`, `ElevationTracker`, `PowerStats`, `HeartRateStats`, `CadenceStats`, `zone_index`, input structs, `UserProfile`.
- Produces `struct RideSnapshot` (all `std::optional` unless noted):
  - `RideTimer::State state; Millis elapsed_ms; Millis moving_ms;` (plain)
  - `speed_mps, avg_speed_mps, max_speed_mps` (float); `double distance_m` (plain)
  - `altitude_m, grade_pct` (float); `float ascent_m, descent_m` (plain)
  - `heart_rate, avg_heart_rate, max_heart_rate, hr_zone` (int)
  - `power_3s, power_10s, power_instant, avg_power, max_power, normalized_power, power_zone` (int); `intensity_factor, tss` (float); `double kilojoules` (plain)
  - `cadence_rpm` (float), `avg_cadence` (int), `temperature_c` (float)
  - `std::optional<std::int64_t> utc_s; bool gps_fix; bool hr_connected; bool power_connected; bool speed_connected; bool cadence_connected; std::optional<int> battery_pct;`
- Produces `class RideEngine`:
  - `explicit RideEngine(UserProfile profile);`
  - `void on_gnss(const GnssFix&); void on_baro(const BaroSample&); void on_heart_rate(const HeartRateSample&); void on_power(const PowerSample&); void on_speed(const SpeedSample&); void on_cadence(const CadenceSample&); void set_battery_pct(std::optional<int>);`
  - `void start(Millis); void pause(Millis); void resume(Millis); void stop(Millis);`
  - `void tick(Millis now);` call once per second: updates the timer with `speed_mps(now)`, feeds each stats class one second of the latest fresh value (or empty if stale), feeds `on_distance`
  - `const RideSnapshot& snapshot() const;` rebuilt at the end of `tick` and after start/pause/resume/stop
  - `const UserProfile& profile() const;`

Rules: `*_connected` means a sample of that kind arrived within `kStaleMs`. `cadence_rpm` comes from a fresh `CadenceSample`, else from the power meter's cadence. `avg_speed_mps = distance / moving time`, empty while moving time is under 1 s. `utc_s` is the latest fix's `utc_s` advanced by the time since that fix. `power_instant` and `heart_rate` are empty when stale. Zones use the profile percentages.

- [ ] **Step 1: Write the failing tests**

```cpp
TEST_CASE("idle engine shows no live metrics") // fresh engine: speed empty, distance 0, state kIdle
TEST_CASE("start, ride 60 s at 8 m/s with HR 140 and 200 W") // fixes at t = 0..60 s, no wheel sensor: distance_m == Approx(480), avg_power 200, hr_zone 2 (14000 < 190*80)
TEST_CASE("hr strap disconnect shows -- but keeps average") // HR samples stop at t=30 s: at t=34 s heart_rate empty, hr_connected false, avg_heart_rate unchanged
TEST_CASE("cadence falls back to power meter") // PowerSample with cadence 88, no CadenceSample => cadence_rpm 88
TEST_CASE("utc advances between fixes") // fix utc 1'700'000'000 at t=1000, tick at 3500 => utc_s 1'700'000'002
TEST_CASE("pause stops distance accumulation")
```

- [ ] **Step 2: Run, expect failure.**
- [ ] **Step 3: Implement `RideEngine`.**
- [ ] **Step 4: Run, expect pass.**
- [ ] **Step 5: Commit** `feat(core): ride engine facade and snapshot`

---

### Task 8: Field formatting

**Files:**
- Create: `core/ride/fields.hpp/.cpp`, `tests/test_fields.cpp`

**Interfaces:**
- Produces:
  - `enum class FieldId { kSpeed, kAvgSpeed, kMaxSpeed, kDistance, kMovingTime, kElapsedTime, kTimeOfDay, kAltitude, kAscent, kDescent, kGrade, kHeartRate, kAvgHeartRate, kMaxHeartRate, kPower3s, kPower10s, kPower, kAvgPower, kMaxPower, kNormalizedPower, kIntensityFactor, kTss, kKilojoules, kCadence, kAvgCadence, kTemperature, kBattery };`
  - `enum class ZoneKind { kNone, kHeartRate, kPower };`
  - `struct FormattedField { std::string label; std::string value; std::string unit; ZoneKind zone_kind = ZoneKind::kNone; std::optional<int> zone; };`
  - `FormattedField format_field(FieldId id, const RideSnapshot& s, Units units, int utc_offset_min = 0);`
  - `std::string format_duration(Millis ms);` `H:MM:SS` from one hour, `M:SS` below; hours unbounded
  - `int max_value_chars(FieldId id);` width of the widest expected value in digit widths, counting `.` and `:` as half a digit and rounding up; used by layout. Exact values: speed fields 4 ("88.8"), distance 5 ("888.8"), all time fields 6 ("8:88:88"), power fields 4, HR fields 3, grade 5 ("-88.8"), altitude 5, ascent and descent 5, IF 4 ("8.88"), TSS 3, kJ 4, cadence fields 3, temperature 3, battery 3

Copy and rules: labels are upper case short names (`SPEED`, `AVG SPD`, `MAX SPD`, `DIST`, `TIME`, `ELAPSED`, `CLOCK`, `ALT`, `ASCENT`, `DESCENT`, `GRADE`, `HR`, `AVG HR`, `MAX HR`, `PWR 3S`, `PWR 10S`, `POWER`, `AVG PWR`, `MAX PWR`, `NP`, `IF`, `TSS`, `KJ`, `CAD`, `AVG CAD`, `TEMP`, `BATT`). Metric units `km/h`, `km`, `m`, `°C`; imperial `mph`, `mi`, `ft`, `°F`. Speed has one decimal. Distance has two decimals below 100 and one decimal from 100 in the display unit. Grade has one decimal and unit `%`. IF has two decimals. Others are integers. Empty value is `--`. Time of day is `HH:MM` 24 h from `utc_s + utc_offset_min`.

- [ ] **Step 1: Write the failing tests**

```cpp
TEST_CASE("speed metric and imperial") // 10 m/s -> "36.0" km/h; -> "22.4" mph
TEST_CASE("distance precision switch") // 99'994 m -> "99.99"; 123'456 m -> "123.5"; imperial 160'934.4 m -> "100.0" mi
TEST_CASE("durations") // 59'000 -> "0:59"; 3'723'000 -> "1:02:03"; 36'252'000 -> "10:04:12"
TEST_CASE("missing values show --") // default snapshot: heart rate value "--", unit "bpm"
TEST_CASE("power zone attached") // power_3s 260, power_zone 3 -> zone_kind kPower, zone 3
TEST_CASE("altitude in feet") // 100 m -> "328" ft
TEST_CASE("time of day with offset") // utc 1'700'000'000 (22:13 UTC), offset -300 -> "17:13"
TEST_CASE("every FieldId formats without crashing on an empty snapshot")
```

- [ ] **Step 2: Run, expect failure.**
- [ ] **Step 3: Implement.** Use `std::snprintf` into a small buffer, not iostreams.
- [ ] **Step 4: Run, expect pass.**
- [ ] **Step 5: Commit** `feat(core): field formatting with metric and imperial units`

---

### Task 9: GPX track reader, synthetic ride fixture and replay

**Files:**
- Create: `core/io/gpx.hpp/.cpp`, `core/replay/replay.hpp/.cpp`, `tools/fixtures/make_synthetic_ride.py`, `tests/fixtures/synthetic_ride.gpx` (generated), `tests/test_gpx.cpp`, `tests/test_replay.cpp`
- Modify: `cmake/deps.cmake` (make tinyxml2 available; link `hog_core` to `tinyxml2::tinyxml2` privately), `tests/CMakeLists.txt` (define `HOG_FIXTURE_DIR` to the absolute `tests/fixtures` path)

**Interfaces:**
- Produces:
  - `struct TrackPoint { double utc_s; LatLon pos; std::optional<float> ele_m; std::optional<int> hr; std::optional<int> cad; std::optional<int> power; std::optional<float> temp_c; };`
  - `std::optional<double> parse_iso8601_utc(std::string_view text);` accepts `2026-12-11T08:00:00Z` and fractional seconds `...00.250Z`
  - `std::vector<TrackPoint> parse_gpx_track(std::string_view xml);` reads every `trkpt` in every `trkseg`; reads `<ele>`, `<time>`; Garmin `gpxtpx:TrackPointExtension` children `hr`, `cad`, `atemp` matched by local name ignoring the prefix; power from a `power` element anywhere under `<extensions>` (Strava style). Points without `<time>` are dropped. Empty vector on malformed XML.
  - `class Replay { public: explicit Replay(std::vector<TrackPoint> points); void advance_to(Millis now, RideEngine& engine); bool finished() const; Millis duration_ms() const; };` replay time 0 is the first point. Each crossed point emits a `GnssFix` (valid, hdop 0.8, sats 12, `speed_mps` from the distance and time to the previous point, `alt_m` from `ele`, `utc_s` floored), plus `HeartRateSample`, `PowerSample` (with `cad` as cadence) or `CadenceSample` when there is cadence but no power.

Fixture (generated by `make_synthetic_ride.py`, deterministic, 1 Hz, start 2026-06-14T07:00:00Z at 45.0 N 7.0 E heading north using the same 6371008.8 m radius):

| Segment | Seconds | Speed m/s | Elevation change | Power W | HR | Cadence |
|---|---|---|---|---|---|---|
| Flat | 0 to 600 | 8 | 0 (start 300 m) | 200 | 140 | 90 |
| Climb | 600 to 1200 | 5 | +0.2 m/s (to 420 m) | 280 | 160 | 80 |
| Stopped | 1200 to 1260 | 0 | 0 | 0 | 120 | 0 |
| Descent | 1260 to 1800 | 10 | -0.2222 m/s (to 300 m) | 100 | 130 | 85 |

Expected totals: distance 13 200 m, ascent and descent 120 m, moving time about 1740 s.

- [ ] **Step 1: Write the generator and produce the fixture.** `python3 tools/fixtures/make_synthetic_ride.py > tests/fixtures/synthetic_ride.gpx`. Output uses `xmlns:gpxtpx="http://www.garmin.com/xmlschemas/TrackPointExtension/v1"` for hr, cad and atemp (fixed 18 °C) and a bare `<power>` element inside `<extensions>`.

- [ ] **Step 2: Write the failing tests**

```cpp
TEST_CASE("iso8601") // "2026-06-14T07:00:00Z" -> 1781420400.0; "...07:00:00.250Z" -> +0.25; "garbage" -> nullopt
TEST_CASE("fixture parses") // 1801 points; first hr 140, power 200, cad 90, ele 300; points[1200].power == 0
TEST_CASE("prefixless and prefixed extensions") // inline GPX string with <ns3:hr> instead of <gpxtpx:hr>
TEST_CASE("malformed xml gives empty vector")
TEST_CASE("replay of synthetic ride matches known totals") {
  // load fixture, RideEngine e{UserProfile{}}, Replay r{pts}; e.start(0);
  // for t = 0..1800000 step 1000: r.advance_to(t, e); e.tick(t);
  // distance_m within 0.5% of 13200; ascent_m and descent_m within 110..122;
  // moving_ms within 1735000..1745000; avg_power within 1 of the time-weighted mean of present samples;
  // max_speed 36.0 km/h within 0.1
}
```

- [ ] **Step 3: Run, expect failure.**
- [ ] **Step 4: Implement `gpx.cpp` (tinyxml2) and `replay.cpp`.** `parse_iso8601_utc` uses days-from-civil arithmetic, not `timegm`, so it builds the same on ESP-IDF.
- [ ] **Step 5: Run, expect pass.**
- [ ] **Step 6: Commit** `feat(core): GPX track reader, synthetic ride fixture and replay`

---

### Task 10: Button decoding

**Files:**
- Create: `hal/input.hpp`, `hal/input.cpp`, `tests/test_input.cpp`
- Modify: `core/CMakeLists.txt` (add `hal/input.cpp` to `hog_core`)

**Interfaces:**
- Produces:
  - `enum class Key { kPower, kLap, kStart };`  (physical keys; Phase 4 maps GPIO or helper-chip codes onto these)
  - `enum class Press { kShort, kLong };`
  - `struct ButtonEvent { Key key; Press press; };`
  - `class ButtonDecoder { public: std::optional<ButtonEvent> update(Key key, bool down, Millis now); std::optional<ButtonEvent> poll(Millis now); };` Long press fires once at 1000 ms while still held (from `poll` or `update`); release after a long press emits nothing; release before 1000 ms emits a short press; presses shorter than 30 ms are ignored as bounce.
  - `enum class Action { kNone, kNextPage, kPrevPage, kStartPause, kLap, kStopRide, kToggleTheme, kMenu };`
  - `Action map_button(ButtonEvent e, RideTimer::State state);` default table: Power short = `kNextPage`; Power long = `kMenu`; Lap short = `kLap` while recording or paused, `kPrevPage` otherwise; Lap long = `kToggleTheme`; Start short = `kStartPause`; Start long = `kStopRide` when not Idle, `kNone` when Idle.

- [ ] **Step 1: Write the failing tests** for short press, long press firing once at 1000 ms via `poll`, bounce under 30 ms, two keys interleaved, and every row of the mapping table.
- [ ] **Step 2: Run, expect failure.**
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run, expect pass.**
- [ ] **Step 5: Commit** `feat(hal): button decoder and action mapping`

---

### Task 11: Fonts, theme and page layout math

**Files:**
- Create: `tools/fonts/freeze_tnum.py`, `tools/fonts/build_fonts.sh`, `ui/fonts/*.c` (generated), `ui/fonts/fonts.hpp`, `ui/fonts/OFL.txt`, `ui/lv_conf.h`, `ui/theme.hpp/.cpp`, `ui/layout.hpp/.cpp`, `ui/CMakeLists.txt`, `tests/test_layout.cpp`
- Modify: `CMakeLists.txt` (add `ui/` when `HOG_BUILD_SIM` is on), `cmake/deps.cmake` (make LVGL available with `LV_CONF_PATH` pointing at `ui/lv_conf.h`)

**Interfaces:**
- Produces fonts (LVGL `lv_font_t`, 4 bpp), all from Barlow Semi Condensed:
  - Numerals, SemiBold with tabular digits frozen, glyphs `0123456789.:-–` and space: `hog_num_96`, `hog_num_72`, `hog_num_56`, `hog_num_44`, `hog_num_32`, `hog_num_24`
  - Text, Medium, ASCII 0x20-0x7E plus `°`: `hog_text_12`, `hog_text_14`, `hog_text_18`
- `freeze_tnum.py <in.ttf> <out.ttf>` rewrites the cmap so U+0030..U+0039 point at the glyphs the font's `tnum` GSUB feature substitutes (`zero.tf` ... `nine.tf` in Barlow). It exits non-zero if the ten resulting advance widths are not identical.
- `build_fonts.sh` downloads `BarlowSemiCondensed-SemiBold.ttf` and `BarlowSemiCondensed-Medium.ttf` from `https://raw.githubusercontent.com/google/fonts/main/ofl/barlowsemicondensed/` into `tools/fonts/.cache/`, runs `freeze_tnum.py` on SemiBold, then `npx -y lv_font_conv@1.5.3 --bpp 4 --format lvgl --no-compress` per size into `ui/fonts/`. Generated files are committed, so normal builds need neither Node nor network.
- Produces `ui/theme.hpp`:
  - `enum class ThemeMode { kLight, kDark };`
  - `struct Palette { lv_color_t bg, surface, text, text_muted, divider, accent, alert, paused; };`
  - `const Palette& palette(ThemeMode mode);`
  - `lv_color_t zone_color(ZoneKind kind, int zone);`
  - Values: dark `bg 0x0B0D10, surface 0x161A20, text 0xF5F7FA, text_muted 0x8A94A6, divider 0x262C35`; light `bg 0xFFFFFF, surface 0xF1F3F6, text 0x0B0D10, text_muted 0x5B6577, divider 0xD9DEE5`; both `accent 0xFF6B1A, alert 0xE5484D, paused 0xF5A524`. Power zones 1-7: `0x8A94A6, 0x2D9CDB, 0x27AE60, 0xF2C94C, 0xF2994A, 0xEB5757, 0x9B51E0`. HR zones 1-5: the first, second, third, fifth and sixth of those.
- Produces `ui/layout.hpp` (pure C++, no LVGL include, compiled into `hog_core`'s sibling library `hog_layout` so host tests link it without LVGL):
  - `struct PageLayout { std::string name; std::vector<std::vector<FieldId>> rows; std::vector<int> row_weights; };` (`row_weights` same length as `rows`)
  - `std::vector<PageLayout> default_pages();` exactly:
    - `RIDE`: rows `[kSpeed]`, `[kPower3s, kHeartRate]`, `[kDistance, kMovingTime]`, `[kAvgSpeed, kAscent]`, weights `2,1,1,1`
    - `POWER`: rows `[kPower3s]`, `[kAvgPower, kNormalizedPower]`, `[kCadence, kKilojoules]`, `[kIntensityFactor, kTss]`, weights `2,1,1,1`
    - `CLIMB`: rows `[kGrade]`, `[kAltitude, kAscent]`, `[kSpeed, kHeartRate]`, weights `2,1,1`
    - `TIME`: rows `[kMovingTime]`, `[kElapsedTime]`, `[kTimeOfDay, kDistance]`, weights `1,1,1`
  - `struct CellRect { int x, y, w, h; FieldId field; };`
  - `std::vector<CellRect> compute_cells(const PageLayout& page, int width, int height, int gap);` rows split height by weight (remainder pixels to the last row), cells in a row split width equally, `gap` px between rows and between cells
  - `enum class NumeralSize { k24, k32, k44, k56, k72, k96 };`
  - `NumeralSize choose_numeral_size(int cell_w, int cell_h, int max_chars);` the largest size where `max_chars * digit_advance(px) <= cell_w - 12` and `digit_height(px) + 22 <= cell_h` (22 px reserved for the label row and bottom padding), else `k24`. From Barlow's metrics (tabular advance 507/1000 em, digit height 721/1000 em): `digit_advance(px) = round(0.507 * px)`, `digit_height(px) = round(0.72 * px)`. Fitting on the digit height, not the font line height, is deliberate: `FieldView` positions the value label by its baseline so the empty ascender area may overflow the cell top harmlessly.
- Produces `ui/fonts/fonts.hpp`: `const lv_font_t* numeral_font(NumeralSize s);`

- [ ] **Step 1: Write the failing layout tests**

```cpp
TEST_CASE("default pages") // 4 pages named RIDE, POWER, CLIMB, TIME; rows and weights exactly as specified
TEST_CASE("cells tile the page area") // RIDE in 240x300 gap 2: 7 cells, hero cell w 240, no overlaps, union height == 300
TEST_CASE("hero speed cell gets the 96 px numerals") // choose_numeral_size(240, 117, 4) == k96
TEST_CASE("half width power cell") // choose_numeral_size(119, 58, 4) == k44
TEST_CASE("half width time cell") // choose_numeral_size(119, 58, 6) == k32
TEST_CASE("nothing fits returns smallest") // choose_numeral_size(20, 10, 5) == k24
```

- [ ] **Step 2: Run, expect failure.**
- [ ] **Step 3: Generate fonts.** `pip install fonttools` then `tools/fonts/build_fonts.sh`. Expected: 9 `.c` files in `ui/fonts/`, and `freeze_tnum.py` prints `tabular advance 507`. Copy Barlow's `OFL.txt` from the same Google Fonts directory.
- [ ] **Step 4: Implement `layout.cpp`, `theme.cpp`, `lv_conf.h`** (16-bit color, `LV_USE_SDL 1`, `LV_FONT_MONTSERRAT_14 1` for status icons, `LV_USE_SNAPSHOT 1`, memory 256 KB, `LV_USE_LOG 1` at warn level), and `ui/CMakeLists.txt` building `hog_layout` (layout only) and `hog_ui` (fonts, theme, widgets; links `lvgl` and `hog_core`).
- [ ] **Step 5: Run** `cmake --build build && ctest --test-dir build --output-on-failure`. Expected: all pass, and LVGL compiles.
- [ ] **Step 6: Commit** `feat(ui): Barlow numeral fonts, theme palettes and page layout`

---

### Task 12: Ride screen widgets and app

**Files:**
- Create: `ui/field_view.hpp/.cpp`, `ui/status_bar.hpp/.cpp`, `ui/ride_screen.hpp/.cpp`, `ui/app.hpp/.cpp`

**Interfaces:**
- Consumes: `format_field`, `max_value_chars`, `compute_cells`, `choose_numeral_size`, `numeral_font`, `palette`, `zone_color`, `RideSnapshot`, `Action`, `map_button`, `ButtonEvent`.
- Produces:
  - `class FieldView { public: FieldView(lv_obj_t* parent, CellRect rect); void set(const FormattedField& f, const Palette& p); };` label top-left in `hog_text_12` muted, unit top-right in `hog_text_12` muted, value centred horizontally in the chosen numeral font with its baseline 6 px above the cell bottom (label top y = `cell_h - 6 - (font->line_height - font->base_line)`). A present zone draws a 4 px bar along the cell's left edge in `zone_color`; no zone, no bar.
  - `class StatusBar { public: explicit StatusBar(lv_obj_t* parent); void set(const RideSnapshot& s, int utc_offset_min, const Palette& p); };` 20 px: clock `HH:MM` left in `hog_text_14`; right side LVGL symbols in Montserrat 14 for GPS (accent when fix, muted otherwise), Bluetooth (accent when any sensor connected), and battery icon plus `NN%`.
  - `class RideScreen { public: RideScreen(std::vector<PageLayout> pages, Units units, int utc_offset_min); lv_obj_t* root() const; void set_theme(ThemeMode m); void next_page(); void prev_page(); int page_index() const; void update(const RideSnapshot& s); };` A page indicator of small dots sits centered 6 px above the bottom edge. A state chip appears centered over the bottom of the page: `PRESS START` (accent) when Idle, `PAUSED` (paused color) when Paused, `AUTO PAUSE` (paused color) when AutoPaused, `SAVED` (muted) when Stopped; hidden while Running. Page change is instant and also bound to horizontal swipe gestures on the page area.
  - `class App { public: App(RideEngine& engine, ThemeMode initial); void handle(ButtonEvent e, Millis now); void refresh(); RideScreen& ride_screen(); ThemeMode theme() const; };` `handle` applies `map_button`: `kStartPause` starts when Idle, pauses when Running or AutoPaused, resumes when Paused; `kStopRide` stops; `kNextPage`/`kPrevPage` move pages; `kToggleTheme` swaps light and dark; `kLap` and `kMenu` do nothing in this phase. `refresh` pushes `engine.snapshot()` into the screen.

- [ ] **Step 1: Build check.** No unit tests for LVGL widgets in this task; the screenshot tests in Task 13 verify rendering. Add a compile-only test target `hog_ui_smoke` that constructs `App` against an LVGL display created with `lv_display_create(240, 320)` and a no-op flush callback, calls `refresh()` once, and checks `ride_screen().page_index() == 0`. Register it with CTest.
- [ ] **Step 2: Run, expect failure** (classes missing).
- [ ] **Step 3: Implement the four classes.** Rebuild only labels whose text changed in `update` to keep redraws small.
- [ ] **Step 4: Run** `ctest --test-dir build --output-on-failure`. Expected: all pass including `hog_ui_smoke`.
- [ ] **Step 5: Commit** `feat(ui): field views, status bar, ride screen and app`

---

### Task 13: Simulator (interactive and headless screenshots)

**Files:**
- Create: `platform/sim/CMakeLists.txt`, `platform/sim/main.cpp`, `platform/sim/headless.hpp/.cpp`, `platform/sim/sdl_input.hpp/.cpp`, `tests/test_sim_screenshots.cmake`
- Modify: `CMakeLists.txt` (add `platform/sim` when SDL2 is found), `cmake/deps.cmake` (stb include dir), `.github/workflows/ci.yml` (run screenshots, upload `out/screens` as an artifact named `simulator-screens`), `README.md` (simulator usage)

**Interfaces:**
- Consumes: `Replay`, `parse_gpx_track`, `RideEngine`, `App`, `ButtonDecoder`, `Key`.
- Produces executable `hog_sim` with options:
  - `--replay <file.gpx>` ride to replay (default: the synthetic fixture path compiled in)
  - `--rate <x>` replay speed multiplier, default 1
  - `--theme light|dark`, default light
  - `--headless --at <s1,s2,...> --out <dir>`: no window; for each listed replay second, advance the replay and engine to that second (auto-start the ride at second 0), then for every page and both themes save `<dir>/<page>-<theme>-<second>s.png`
  - Interactive keys: `1` = Power, `2` = Lap, `3` = Start (held for long press), `Esc` quits. Window is 240x320 at zoom 2.
- `headless.hpp`: `class HeadlessDisplay { public: HeadlessDisplay(); void render(); bool save_png(const std::string& path) const; };` creates an LVGL display with a full-size RGB565 draw buffer and a flush callback that copies into a framebuffer; `save_png` converts RGB565 to RGB888 and writes with `stbi_write_png`.

- [ ] **Step 1: Write the screenshot check.** `tests/test_sim_screenshots.cmake` runs `hog_sim --headless --at 300,900,1230 --out <build>/screens` and fails unless 24 PNGs exist (4 pages x 2 themes x 3 times). Register it with `add_test(NAME sim_screenshots COMMAND ${CMAKE_COMMAND} -P ...)`.
- [ ] **Step 2: Run, expect failure** (`hog_sim` missing).
- [ ] **Step 3: Implement `main.cpp`, `headless.cpp`, `sdl_input.cpp`.** Interactive mode drives `lv_timer_handler()` in a loop, ticks the engine and replay once per simulated second, polls `ButtonDecoder` every loop, and sleeps until the next LVGL timer is due.
- [ ] **Step 4: Run** `cmake --build build && ctest --test-dir build --output-on-failure`. Expected: all pass, 24 PNGs written.
- [ ] **Step 5: Inspect the screenshots.** Open `build/screens/RIDE-light-300s.png`, `RIDE-dark-900s.png`, `CLIMB-light-900s.png` and `RIDE-light-1230s.png` with the Read tool and confirm: speed reads `28.8` km/h at 300 s and `18.0` at 900 s; grade reads about `4.0` on CLIMB at 900 s; the HR zone bar is visible; the `AUTO PAUSE` chip shows at 1230 s; no text is clipped or overlapping. Fix any issue before committing.
- [ ] **Step 6: Commit** `feat(sim): SDL simulator with ride replay and headless screenshots`

---

### Task 14: Hand-off for UI review

**Files:**
- Modify: `README.md` (add a "Screens" section embedding three PNGs), `docs/screens/` (copy the light and dark RIDE screens at 900 s and the CLIMB light screen)

- [ ] **Step 1: Copy the selected screenshots** into `docs/screens/` at 2x scale (render with a temporary `--scale 2` option on `HeadlessDisplay::save_png` using nearest-neighbour, so pixels stay crisp in the README).
- [ ] **Step 2: Run the full suite once more** `ctest --test-dir build --output-on-failure`. Expected: all pass.
- [ ] **Step 3: Commit** `docs: simulator screenshots for UI review`
- [ ] **Step 4: Push and open a draft PR**, send the screenshots to the user, and ask for reactions on the look before Phase 2 builds on it.
