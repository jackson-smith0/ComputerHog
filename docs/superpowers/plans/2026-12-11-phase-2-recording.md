# Phase 2: Recording Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Record rides to FIT files that Strava accepts, with laps, a crash-safe journal, a save/discard prompt, a ride summary screen, and settings that survive a restart.

**Architecture:** Pure C++ in `core/` behind a small `Storage` interface (in-memory for tests, a directory on the host, eMMC in Phase 4). `RideEngine` gains laps; a `Recorder` turns engine snapshots into a FIT file written as the ride goes, plus a 10 s state checkpoint for recovery. `App` gains the end-of-ride flow and drives the recorder once per second.

**Tech Stack:** C++20, doctest, cJSON, LVGL 9.6, Python `fitdecode` (test only).

**Spec:** `docs/superpowers/specs/2026-12-11-computerhog-design.md` (Phase 2), approved plan "Phase 2: ride recording, laps, ride summary and saved settings".

## Global Constraints

- Build flags `-Werror -fno-exceptions -fno-rtti`; no LVGL 9.6 deprecated APIs.
- FIT written from the public FIT protocol: 14-byte header, protocol 1.0 (0x10), profile version 2132, little-endian, Garmin CRC-16, timestamps in seconds since 1989-12-31T00:00:00Z (Unix minus 631065600).
- `manufacturer` = 255 (development), `product` = 1, sport cycling (2), sub sport road (7).
- Record messages at 1 Hz only while the timer runs; absent values are the FIT invalid value of their base type.
- Journal sync and state checkpoint every 10 s; recovery loses at most the last 10 s.
- New field keys are a file format and never change: `lap_number`, `lap_time`, `lap_distance`, `lap_avg_speed`, `lap_avg_power`, `lap_avg_heart_rate`, `last_lap_time`.
- Settings and pages files: bad values are reported and replaced by defaults, never fatal.
- Any UI change regenerates README screens (`tools/update_screens.sh`) and the editor catalogue (`tools/update_editor_catalog.sh`) in the same commit.

## Review Focus

1. Ride stopped with no GNSS time ever (indoor trainer ride): timestamps must still be sane (fall back to the host clock).
2. Power cut during the 10 s window or mid-message: recovered file decodes and totals match the truncated records.
3. Lap pressed while paused or auto-paused: lap still closes, lap timer time excludes paused time.
4. Long press Start while idle, or a second stop prompt while one is open: no ride ends, no crash.
5. `settings.json` with wrong types (string FTP, negative max HR, zone bounds out of order): each reported, defaults used.

---

### Task 1: Storage interface

**Files:** Create `hal/storage.hpp`, `hal/mem_storage.hpp/.cpp`, `platform/host/dir_storage.hpp/.cpp` (library `hog_host`); Test `tests/test_storage.cpp`.

**Produces:**
```cpp
class Storage {  // paths are relative, '/' separated
 public:
  virtual ~Storage() = default;
  virtual bool append(std::string_view path, std::span<const std::uint8_t> data) = 0;  // creates
  virtual bool write_at(std::string_view path, std::size_t offset, std::span<const std::uint8_t> data) = 0;
  virtual bool sync(std::string_view path) = 0;
  virtual bool truncate(std::string_view path, std::size_t size) = 0;
  virtual std::optional<std::vector<std::uint8_t>> read(std::string_view path) = 0;
  virtual bool write_atomic(std::string_view path, std::span<const std::uint8_t> data) = 0;  // tmp + rename
  virtual bool rename(std::string_view from, std::string_view to) = 0;
  virtual bool remove(std::string_view path) = 0;
  virtual bool exists(std::string_view path) = 0;
  virtual std::vector<std::string> list(std::string_view dir) = 0;  // file names, sorted
};
class MemStorage : public Storage { /* map<string, vector<uint8_t>>; synced_size(path) for power-cut tests;
                                       power_cut() drops unsynced bytes of every file */ };
class DirStorage : public Storage { explicit DirStorage(std::filesystem::path root); };
```
- [ ] Tests (run against both implementations): append then read; write_at patches bytes; truncate; write_atomic replaces; rename/remove/exists; list sorted; MemStorage power_cut keeps only synced bytes.
- [ ] Implement, run `hog_tests -tc="storage*"`, commit `feat(hal): storage interface with memory and directory backends`.

### Task 2: Laps in the ride engine and new fields

**Files:** Create `core/ride/lap.hpp/.cpp`; Modify `core/ride/ride_engine.hpp/.cpp`, `core/ride/snapshot.hpp`, `core/ride/fields.hpp/.cpp`, `ui/app.cpp`; Tests `tests/test_lap.cpp`, `tests/test_ride_engine.cpp`, `tests/test_fields.cpp`.

**Produces:**
```cpp
struct LapSummary { int index; Millis start_elapsed_ms, elapsed_ms, timer_ms; double distance_m;
  std::optional<float> avg_speed_mps, max_speed_mps; std::optional<int> avg_hr, max_hr, avg_cadence,
  avg_power, max_power; float ascent_m, descent_m; bool session_end; };
RideEngine::lap(Millis now); RideEngine::reset();  // reset keeps profile and sensor samples
const std::vector<LapSummary>& RideEngine::laps() const;  // closed laps; stop() closes the last one
RideSnapshot gains: int lap_number; Millis lap_ms; double lap_distance_m; optional<float> lap_avg_speed_mps;
  optional<int> lap_avg_power, lap_avg_heart_rate; optional<Millis> last_lap_ms;
```
- [ ] Tests: over the synthetic ride, laps at 600 s and 1200 s give 3 laps after stop whose timer times and distances sum to the ride totals (±1 s, ±1 m); lap while paused closes the lap without adding paused time; lap before start is ignored; lap fields formatted (`lap_time` "10:00", `last_lap_time` "--" before the first lap); keys round-trip; `App` maps Lap to `engine.lap` only while riding.
- [ ] Implement, regenerate catalogue, run full suite, commit `feat(ride): laps and lap fields`.

### Task 3: FIT encoder

**Files:** Create `core/record/fit.hpp/.cpp`; Test `tests/test_fit.cpp`, `tests/fit_check.py`, `tests/test_fit_decode.cmake`.

**Produces:**
```cpp
std::uint16_t fit_crc(std::span<const std::uint8_t> data, std::uint16_t crc = 0);
std::int64_t fit_time(std::int64_t unix_s);   // unix - 631065600
std::int32_t semicircles(double deg);
struct FitRecord { std::int64_t unix_s; std::optional<LatLon> pos; std::optional<float> alt_m, speed_mps,
  temperature_c; double distance_m; std::optional<int> hr, cadence, power; };
struct FitSession { std::int64_t start_unix_s, end_unix_s; Millis elapsed_ms, timer_ms; RideSnapshot totals; };
class FitEncoder {   // appends complete messages to an output buffer; definitions emitted on first use
 public:
  std::vector<std::uint8_t> header(std::uint32_t data_size) const;  // 14 bytes with header CRC
  void file_id(std::int64_t created_unix_s);
  void timer_event(std::int64_t unix_s, bool start, bool automatic);
  void record(const FitRecord& r);
  void lap(const LapSummary& l, std::int64_t start_unix_s, std::int64_t end_unix_s);
  void session(const FitSession& s, int num_laps);
  void activity(std::int64_t unix_s, Millis timer_ms);
  std::vector<std::uint8_t> take();   // bytes since last take
};
// Fixes the header's data size and CRC and appends the file CRC. `file` holds header + data.
void fit_finish(std::vector<std::uint8_t>& file);
```
- [ ] Tests: CRC of "123456789" bytes is the Garmin CRC-16 of the known vector (0xBB3D); header bytes; a finished minimal file passes `fit_crc(all) == 0`; `fit_check.py` decodes a generated file with fitdecode (CRC checked) and prints message counts and session totals, run from ctest with skip code 77 when fitdecode is missing.
- [ ] Implement, commit `feat(record): FIT encoder`.

### Task 4: Recorder and recovery

**Files:** Create `core/record/recorder.hpp/.cpp`; Test `tests/test_recorder.cpp`.

**Produces:**
```cpp
class Recorder {
 public:
  Recorder(Storage& storage, std::optional<std::int64_t> (*host_utc)());   // host_utc may be null
  // Call once per second after RideEngine::tick. Opens the file on the first recording tick.
  void on_tick(const RideEngine& engine, const std::optional<GnssFix>& fix, Millis now);
  std::optional<std::string> finish(const RideEngine& engine, Millis now);  // after engine.stop: returns "rides/<name>.fit"
  void discard();
  // Closes an interrupted ride left by a power cut. Returns the saved path, if any.
  std::optional<std::string> recover();
  bool active() const;
};
```
- [ ] Tests: replay synthetic ride with laps and a manual pause through engine + recorder into MemStorage, finish: fitdecode-free checks in C++ (CRC valid, decode our own messages: record count == moving seconds ± 1, 3 laps, timer events) and the same file through `fit_check.py`; ride name from start time `2024-...-HHMMSS.fit`; power cut at 905 s then `recover()` gives a valid file whose last record is ≤ 10 s before the cut and session distance matches the last record; recovery with `current.state` deleted still yields a valid file; discard removes both files; no GNSS time uses host clock.
- [ ] Implement, commit `feat(record): crash-safe ride recorder`.

### Task 5: Settings file

**Files:** Create `core/settings/settings_file.hpp/.cpp`; Test `tests/test_settings_file.cpp`.

**Produces:** `struct Settings { UserProfile profile; bool dark_theme = false; int utc_offset_min = 0; };`
`struct SettingsLoad { Settings settings; std::vector<std::string> errors; };`
`SettingsLoad parse_settings_json(std::string_view)`, `std::string write_settings_json(const Settings&)`.
Keys: `version` (1), `units` ("metric"/"imperial"), `theme` ("light"/"dark"), `utc_offset_min` (-720..840), `ftp_w` (50..600), `max_hr` (100..230), `hr_zones_pct` (4 rising ints 30..100), `power_zones_pct` (6 rising ints 30..250), `wheel_mm` (1000..2500), `auto_pause` (bool), `auto_pause_kmh` (1..15).
- [ ] Tests: round-trip; missing file text "" gives defaults and no error; each bad key gives `"<key>: <reason>, using <default>"` and keeps the default.
- [ ] Implement, commit `feat(settings): settings.json`.

### Task 6: End-of-ride flow, lap banner and summary screen

**Files:** Create `ui/end_prompt.hpp/.cpp`, `ui/summary_screen.hpp/.cpp`; Modify `ui/app.hpp/.cpp`, `ui/ride_screen.hpp/.cpp`; Test `tests/test_ui_smoke.cpp`.

**Produces:** `App(RideEngine&, ThemeMode, int utc_offset_min = 0, std::vector<PageLayout> = default_pages(), Recorder* = nullptr)`; `App::tick(const std::optional<GnssFix>&, Millis now)` (feeds recorder, expires banner, refreshes); `enum class AppMode { kRide, kEndPrompt, kDiscardConfirm, kSummary }; AppMode App::mode() const;` `RideScreen::show_banner(std::string)`, `hide_banner()`.
- Stop opens the prompt (pausing a running timer); Power moves the highlight down, Lap up, Start chooses. Save: `engine.stop`, `recorder->finish`, summary. Discard: confirm screen (Discard / Keep), then `engine.stop`, `recorder->discard`, ride pages. Resume: `engine.resume`. Summary: Power/Lap scroll laps, Start returns to ride pages after `engine.reset()`.
- [ ] Tests: each transition above; long press Start while idle does nothing; lap banner shows "LAP 2" and the previous lap time and hides after 3 s.
- [ ] Implement, commit with regenerated README screens `feat(ui): save prompt, summary screen and lap banner`.

### Task 7: Simulator, docs and CI

**Files:** Modify `platform/sim/main.cpp`, `platform/sim/CMakeLists.txt`, `tools/update_screens.sh`, `README.md`, `.github/workflows/ci.yml`, `tests/CMakeLists.txt`; Create `tests/test_sim_record.cmake`.
- `--data-dir <dir>` (default `hog_data`): loads `settings.json` and `pages.json` from it (`--pages` overrides), runs `recover()` at start, saves the theme back on exit, rides go to `<dir>/rides/`.
- `--record` in headless mode: rides the whole replay with laps every 10 min, stops, saves, and prints the FIT path. Headless screenshots add `END`, `SUMMARY` and `LAP` screens in both themes.
- [ ] Test: `sim_record` runs `--headless --record` and decodes the file with `fit_check.py` (skip 77 without fitdecode); README "Recording" and "Settings" sections with the new screens; CI `pip install fitdecode`.
- [ ] Commit `feat(sim): data folder, recording and settings`.

### Task 8: Whole-branch review

- [ ] Fresh reviewer over the custom pages work and Phase 2; fix Critical and Important findings test-first; push; report.
