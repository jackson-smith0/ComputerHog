# Phase 3: Route Navigation and Bluetooth Route Transfer Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Follow a route loaded from Strava or RideWithGPS (GPX, TCX, FIT) with floating turn prompts, off-course and wrong-way alerts, route, elevation and climb pages, and receive routes from a phone over Bluetooth through a web page.

**Architecture:** Everything new below the UI lives in `core/nav` (course model, importers, computed cues, route tracker, climbs, prompter) and `core/transfer` (BLE route transfer protocol), all pure C++ tested on the host. `RideEngine` owns an optional `Navigator` and copies its results into `RideSnapshot`, so fields, pages and the recorder see navigation like any other metric. The UI adds a floating nav banner, three new page kinds and a route picker; the phone side is one static web page.

**Tech Stack:** C++20, CMake/Ninja, doctest, LVGL 9.6, SDL2 simulator, tinyxml2, cJSON, Python 3 (fixture generator), Node + Playwright 1.63.0 (web page tests).

**Spec:** `/root/.claude/plans/i-want-to-make-crispy-harbor-of-f1f5f433-d498-5c4c-9b2d-ed93239f29d5.md` (Phase 3 design, approved), within `docs/superpowers/specs/2026-12-11-computerhog-design.md`.

## Global Constraints

- Builds with `-Werror -fno-exceptions -fno-rtti`; LVGL 9.6 deprecated APIs are errors.
- Any change to how a screen looks: run `tools/update_screens.sh` and commit `docs/screens/` in the same commit; look at the images.
- Any change to layouts, fields, fonts, colours or the page editor: run `tools/update_editor_catalog.sh`, commit `tools/page_editor/catalog.js` and `docs/page-editor.png`.
- Build and test: `cmake -S . -B build -G Ninja && cmake --build build && ctest --test-dir build --output-on-failure`.
- User-facing copy: no em dashes, plain words.
- Off course: more than 50 m from the route for 5 s raises; back within 30 m clears. Wrong way: distance along the route falling for 100 m.
- Turn prompt: appears 250 m before the turn, one beep at 250 m, two beeps at 30 m, clears 20 m after the turn.
- Computed turns: Douglas-Peucker 5 m, bearing over 30 m before and after, turn at 35 degrees or more, slight under 60, sharp over 135, u-turn over 165, merge turns within 40 m.
- Climbs: at least 500 m long, 3% average, 15 m gain, dips under 10 m merged. Gradient colours: green under 4%, yellow 4 to 7, orange 7 to 10, red over 10.
- Route transfer: files up to 4 MB, ack every 4 KB, CRC32 (IEEE, as zlib), routes simplified on load above 100k points.
- No dependency with a licence other than MIT, BSD, zlib, OFL or public domain (repo stays MIT until Phase 4).

## Review Focus

1. Loop routes whose start and end are the same place: at the start the tracker must pick distance 0, not the finish, and at the end it must reach the finish, not jump back to 0.
2. Starting the ride away from the route (car park 400 m off): show off course with distance and a pointer to the nearest route point, then pick up the route where the rider joins it, not only at its start.
3. GPS dropouts while navigating: no fix for 20 s must not raise off course or wrong way, and the next fix resumes tracking.
4. A route sent twice with the same name, or with a name that has slashes or non-ASCII characters: saved under a safe, unique file name, never overwriting a different route silently and never writing outside `routes/`.
5. Routes with no elevation at all (some GPX exports): import, track and prompt normally; elevation and climb pages say "No elevation in this route"; climbing fields show "--".

---

### Task 1: Course model, GPX and TCX import, test fixtures

**Files:**
- Create: `core/nav/course.hpp`, `core/nav/course.cpp`, `core/nav/course_xml.cpp` (GPX and TCX), `tools/fixtures/make_nav_fixtures.py`, `tests/fixtures/nav_route.gpx`, `tests/fixtures/nav_route_cues.tcx`, `tests/fixtures/nav_route_rwgps.gpx`, `tests/fixtures/nav_ride.gpx`, `tests/fixtures/nav_loop.gpx`, `tests/fixtures/nav_flat_noele.gpx`
- Modify: `core/CMakeLists.txt`, `core/io/gpx.cpp` (move `local_name` and `text_number` to `core/io/xml_util.hpp` so both readers share them), `tests/CMakeLists.txt`
- Test: `tests/test_course.cpp`

**Interfaces:**
- Produces:
  ```cpp
  enum class CueKind { kLeft, kRight, kSlightLeft, kSlightRight, kSharpLeft, kSharpRight, kUTurn,
                       kStraight, kSummit, kFood, kWater, kDanger, kGeneric, kFinish };
  struct CoursePoint { LatLon pos; std::optional<float> ele_m; double dist_m = 0; };
  struct Cue { double dist_m = 0; CueKind kind = CueKind::kGeneric; std::string note; };
  struct Course { std::string name; std::vector<CoursePoint> pts; std::vector<Cue> cues;
                  bool cues_from_file = false; bool has_elevation = false;
                  double length_m() const; float total_ascent_m() const; };
  enum class CourseFormat { kGpx, kTcx, kFit };
  std::optional<CourseFormat> sniff_course_format(std::span<const std::uint8_t> bytes);
  std::optional<Course> parse_course(std::span<const std::uint8_t> bytes, std::string fallback_name);
  // Fills dist_m, drops consecutive points under 0.5 m apart, sets has_elevation,
  // simplifies with Douglas-Peucker 2 m when over 100000 points, sorts cues, snaps.
  void finalize_course(Course& c);
  std::optional<Course> parse_course_gpx(std::string_view xml);
  std::optional<Course> parse_course_tcx(std::string_view xml);
  ```
  `parse_course` returns nothing for fewer than 2 points. Name: GPX `trk/name` or `rte/name` or `metadata/name`, TCX `Course/Name`, else `fallback_name`. Ascent uses the 2 m hysteresis from `derive()` in `core/record/recorder.cpp`; move that loop to `float ascent_with_hysteresis(std::span<const float>)` in `core/nav/course.cpp` and call it from `derive()` too.
- GPX cue sources: RideWithGPS `wpt` with `<type>` (Left, Right, Slight Left, Slight Right, Sharp Left, Sharp Right, U-turn, Straight, Summit, Food, Water, Danger, Generic) and `<name>`/`<desc>` as the note, snapped to the nearest route distance (only if within 30 m of the route). TCX `CoursePoint` `PointType` (same names without spaces, plus "Left"/"Right"), `Notes` or `Name` as note, positioned by its `Position`.
- Fixture generator (deterministic, no randomness, origin 45.5000, -122.6500): a 21 km route on a 200 m street grid with, in order, right, left, slight right, sharp left, a 400 m out-and-back spur with a u-turn, right, left; two climbs (1.2 km at 5% and 700 m at 8%) and flat elsewhere; points every 10 m. Writes the Strava-style GPX (`trkpt`, `ele`, no time, no cues), the TCX with `CoursePoint`s, the RideWithGPS GPX with `wpt` cues, a 5 km loop that starts and ends at the same point, a flat GPX with no `ele`, and `nav_ride.gpx`: a timed ride along the route at 8 m/s that takes one wrong turn at the second left (rides 300 m along the wrong street, comes back) and once rides 150 m backwards on a straight. It also prints the expected cue list as `tests/fixtures/nav_route_cues.json` (`[{"dist_m":..,"kind":"right"}, ...]`) for the tests.

- [ ] **Step 1: Write the generator and run it**

Run: `python3 tools/fixtures/make_nav_fixtures.py tests/fixtures`
Expected: the eight files listed above exist; rerunning produces identical bytes (`git diff --stat` empty after a second run).

- [ ] **Step 2: Write the failing tests**

```cpp
TEST_CASE("course: strava gpx has points, elevation, no cues")      // pts > 2000, length 21000 +-100 m, has_elevation, cues empty, !cues_from_file, name "ComputerHog test route"
TEST_CASE("course: tcx course points become cues")                 // cues match nav_route_cues.json kinds in order, each within 5 m; cues_from_file
TEST_CASE("course: rwgps gpx waypoints become cues")               // same check as tcx
TEST_CASE("course: same route in every format has the same line")  // gpx vs tcx: length within 5 m, ascent within 2 m
TEST_CASE("course: no elevation imports, has_elevation false")     // nav_flat_noele.gpx
TEST_CASE("course: untimed points are kept")                        // the existing parse_gpx_track drops them; parse_course_gpx does not
TEST_CASE("course: malformed, empty, single point and non-xml input give nothing") // "", "<gpx>", one trkpt, PNG bytes
TEST_CASE("course: sniff detects gpx, tcx and fit")                 // FIT by ".FIT" at offset 8
TEST_CASE("course: consecutive duplicate points are dropped")
```

- [ ] **Step 3: Run to verify they fail**

Run: `cmake --build build 2>&1 | grep error | head -3`
Expected: compile errors, `core/nav/course.hpp` not found.

- [ ] **Step 4: Implement the course model and the two XML readers**

- [ ] **Step 5: Run the tests and the full suite**

Run: `./build/tests/hog_tests -tc="course*" && ctest --test-dir build --output-on-failure`
Expected: all pass (the recorder recovery tests still pass after moving the hysteresis loop).

- [ ] **Step 6: Commit** (`feat(nav): course model with GPX and TCX import`)

### Task 2: FIT course import

**Files:**
- Create: `core/record/fit_reader.hpp`, `core/record/fit_reader.cpp`, `core/nav/course_fit.cpp`
- Modify: `core/record/fit_scan.cpp` (use the reader), `tools/fixtures/make_nav_fixtures.py` (also writes `tests/fixtures/nav_route.fit`)
- Test: `tests/test_course.cpp`, `tests/test_fit.cpp`

**Interfaces:**
- Produces:
  ```cpp
  struct FitField { std::uint8_t num; std::uint8_t base_type; std::span<const std::uint8_t> raw; };
  struct FitMessage { std::uint16_t global; std::optional<std::uint32_t> timestamp; std::span<const FitField> fields;
                      std::optional<std::int64_t> sint(std::uint8_t num) const;   // nullopt when missing or invalid
                      std::optional<std::uint64_t> uint(std::uint8_t num) const;
                      std::optional<std::string> str(std::uint8_t num) const; };
  struct FitWalk { bool header_ok = false; std::size_t whole_end = 0; bool stopped_early = false; };
  // Calls `on` for every data message. Handles normal and compressed-timestamp headers,
  // big-endian architectures, and skips developer fields. Stops at the first incomplete message.
  FitWalk fit_walk(std::span<const std::uint8_t> file, const std::function<void(const FitMessage&)>& on);
  std::optional<Course> parse_course_fit(std::span<const std::uint8_t> bytes);
  ```
  Course FIT: `course` (31) field 5 name; `record` (20) fields 0/1 position (semicircles), 2 altitude (scale 5, offset 500), 78 enhanced altitude (same scale) preferred; `course_point` (32) fields 2/3 position, 4 distance (cm), 5 type, 6 name. FIT course point types map: 0 generic, 1 summit, 3 water, 4 food, 5 danger, 6 left, 7 right, 8 straight, 16 left fork (left), 17 right fork (right), 19 slight left, 20 sharp left, 21 slight right, 22 sharp right, 23 u-turn, anything else generic. Cue distance comes from the position snap (FIT distances are kept only when position is missing).
- The fixture generator gains a tiny FIT writer (header, definitions, CRC) for `nav_route.fit` with the same line and cues, one message using a compressed-timestamp header and one developer field so both paths are exercised.

- [ ] **Step 1: Failing tests**

```cpp
TEST_CASE("course: fit course matches the tcx route")       // length within 5 m, cue kinds and distances within 5 m
TEST_CASE("course: fit with compressed timestamps and developer fields reads")
TEST_CASE("course: truncated fit course gives the part before the cut or nothing") // cut at 60%: pts cover about 60% or parse_course returns nothing, never crashes
TEST_CASE("fit_walk: recorder output walks to the same records as fit_scan")      // existing fit_sample bytes
```

- [ ] **Step 2: Run, expect compile failure** (`fit_reader.hpp` missing)
- [ ] **Step 3: Implement `fit_walk`, move `fit_scan` onto it, implement `parse_course_fit`, hook into `parse_course`**
- [ ] **Step 4: Run** `./build/tests/hog_tests -tc="course*,fit*" && ctest --test-dir build --output-on-failure`; expected all pass, including `fit_recorded_ride_decodes` and `fit_recovered_ride_decodes`.
- [ ] **Step 5: Commit** (`feat(nav): FIT course import on a shared FIT reader`)

### Task 3: Computed turn cues

**Files:**
- Create: `core/nav/cues.hpp`, `core/nav/cues.cpp`
- Test: `tests/test_cues.cpp`

**Interfaces:**
- Produces:
  ```cpp
  // Turns found from the route shape, plus a finish cue at the end. Values from Global Constraints.
  std::vector<Cue> compute_cues(const std::vector<CoursePoint>& pts);
  // Used by parse_course callers: if the file had no cues, fill them from compute_cues.
  void ensure_cues(Course& c);
  ```
  Bearing before vertex i: from the point 30 m back along the simplified line to the vertex; after: vertex to the point 30 m ahead. Signed change positive = right. Note left empty. A route that ends where it started still gets its finish cue at `length_m()`.

- [ ] **Step 1: Failing tests**

```cpp
TEST_CASE("cues: computed from the strava gpx match the file's cues")  // same kinds in order, distances within 15 m, no extra cues except finish
TEST_CASE("cues: gentle curve under 35 degrees makes no cue")          // synthetic arc of 30 degrees over 200 m
TEST_CASE("cues: zigzag turns 20 m apart merge into one")
TEST_CASE("cues: classification by angle")                             // synthetic corners at 45, 90, 150, 175 degrees -> slight, turn, sharp, u-turn; left vs right sign
TEST_CASE("cues: gps jitter on a straight makes no cue")               // straight line with +-3 m lateral noise every 10 m (fixed pattern)
TEST_CASE("cues: finish cue at the end, also on a loop")
```

- [ ] **Step 2: Run, expect compile failure**
- [ ] **Step 3: Implement**
- [ ] **Step 4: Run** `./build/tests/hog_tests -tc="cues*"`, expect pass
- [ ] **Step 5: Commit** (`feat(nav): compute turn cues from route shape`)

### Task 4: Route tracker

**Files:**
- Create: `core/nav/route_tracker.hpp`, `core/nav/route_tracker.cpp`, `core/nav/local_frame.hpp` (equirectangular projection around the first point)
- Test: `tests/test_route_tracker.cpp`

**Interfaces:**
- Consumes: `Course`, `Cue` (Task 1), `ensure_cues` (Task 3).
- Produces:
  ```cpp
  struct RouteState {
    bool on_route_known = false;        // false until the first fix matched
    double along_m = 0;                 // distance along the route of the matched point
    double off_m = 0;                   // distance from the route
    double remaining_m = 0;
    float ascent_remaining_m = 0;       // 0 when the course has no elevation
    const Cue* next_cue = nullptr;      // first cue with dist_m > along_m - 20
    double to_next_cue_m = 0;
    const Cue* cue_after = nullptr;     // the one after next_cue, for "then"
    bool off_course = false;
    bool wrong_way = false;
    float bearing_to_route_deg = 0;     // absolute bearing from rider to nearest route point
    std::optional<float> heading_deg;   // rider's heading: fix course, else last 10 m of travel
    bool finished = false;              // within 30 m of the end after covering 90% of the route
  };
  class RouteTracker {
   public:
    explicit RouteTracker(Course c);    // calls ensure_cues
    void on_fix(const GnssFix& f);      // invalid fixes and hdop > 5 are ignored
    void tick(Millis now);              // advances the 5 s off-course timer; no fix for 3 s freezes alerts
    const RouteState& state() const;
    const Course& course() const;
  };
  ```
  Matching: search segments in `[last_seg - 5, last_seg + window]` where the window covers 300 m ahead (plus the rider's travel since the last fix); full search when `!on_route_known`, when off course, or when the windowed best is over 50 m and a full search finds one under 30 m. On a tie between two segments within 15 m (crossings, out-and-back, loop start/end) prefer the one nearest the previous `along_m`; on the first fix prefer the smallest `along_m`. Wrong way: track the maximum `along_m` since the last forward progress; raise when it falls 100 m below that maximum while on route; clear when progress resumes 20 m. GPS dropout: keep the last state, alerts frozen.

- [ ] **Step 1: Failing tests** (feed fixes built with the fixture route's points or `nav_ride.gpx` via `Replay`)

```cpp
TEST_CASE("tracker: progress along the route and remaining distance")   // along rises monotonic +-5 m, remaining = length - along
TEST_CASE("tracker: next cue and distance to it")                       // at 250 m before the first right: kind right, to_next 250 +-10
TEST_CASE("tracker: out-and-back spur does not jump to the return leg")
TEST_CASE("tracker: loop start picks 0 and loop end reaches the finish") // Review Focus 1
TEST_CASE("tracker: starting 400 m off the route")                       // Review Focus 2: off_course after 5 s, off_m about 400, bearing points to route; joins mid-route -> along near join point
TEST_CASE("tracker: off course raises after 5 s and clears within 30 m") // 49 m never raises; 55 m for 4 s does not; 5 s does; 35 m keeps it; 29 m clears
TEST_CASE("tracker: wrong way after 100 m backwards, clears on progress")
TEST_CASE("tracker: gps dropout freezes alerts")                         // Review Focus 3: 20 s no fixes, no off_course or wrong_way change
TEST_CASE("tracker: single glitch fix 200 m away is ignored")            // one fix only: no off_course (5 s rule), along unchanged
TEST_CASE("tracker: finished at the end")
TEST_CASE("tracker: course without elevation has zero ascent remaining") // Review Focus 5
TEST_CASE("tracker: nav_ride replay raises off course once and wrong way once")
```

- [ ] **Step 2: Run, expect compile failure**
- [ ] **Step 3: Implement**
- [ ] **Step 4: Run** `./build/tests/hog_tests -tc="tracker*"`, expect pass
- [ ] **Step 5: Commit** (`feat(nav): route tracker with off-course and wrong-way detection`)

### Task 5: Climbs, Navigator in the engine, navigation fields

**Files:**
- Create: `core/nav/climbs.hpp`, `core/nav/climbs.cpp`, `core/nav/navigator.hpp`, `core/nav/navigator.cpp`
- Modify: `core/ride/snapshot.hpp`, `core/ride/ride_engine.hpp/.cpp`, `core/ride/fields.hpp/.cpp`, `tests/test_fields.cpp` (count 34 -> 40), `tools/page_editor/catalog.js` and `docs/page-editor.png` (regenerated)
- Test: `tests/test_climbs.cpp`, `tests/test_navigator.cpp`, `tests/test_fields.cpp`

**Interfaces:**
- Produces:
  ```cpp
  struct Climb { double start_m, end_m; float gain_m; float avg_grade_pct; };
  std::vector<Climb> find_climbs(const Course& c);    // empty without elevation
  // Gradient band for colouring: 0 green (<4%), 1 yellow (4-7), 2 orange (7-10), 3 red (>10).
  int grade_band(float grade_pct);

  class Navigator {   // owns the course, tracker and climbs
   public:
    explicit Navigator(Course c);
    void on_fix(const GnssFix& f);
    void tick(Millis now);
    void fill(RideSnapshot& s) const;  // ETA in UTC; the field formats it in local time
    const RouteTracker& tracker() const;
    const std::vector<Climb>& climbs() const;
    const Climb* current_or_next_climb() const;          // nullptr after the last climb
  };
  ```
  `RideEngine`: `void set_route(std::optional<Course> c);` (nullopt stops navigation), `const Navigator* navigator() const;`. `on_gnss` forwards valid fixes, `tick` calls `nav_->tick(now)` and `nav_->fill(snap_)` at the end of `rebuild`. `reset()` keeps the route (a new ride on the same route).
  `RideSnapshot` gains: `bool nav_active = false; double route_along_m = 0; std::optional<double> route_remaining_m; std::optional<float> route_ascent_remaining_m; std::optional<double> turn_distance_m; std::optional<CueKind> next_cue; std::string next_cue_note; std::optional<CueKind> cue_after; std::optional<double> cue_after_gap_m; bool off_course = false; bool wrong_way = false; double off_route_m = 0; std::optional<float> bearing_to_route_deg; std::optional<float> heading_deg; std::optional<std::int64_t> eta_utc_s; std::optional<double> climb_remaining_m; std::optional<float> climb_ascent_left_m; bool route_finished = false;`. ETA = `utc_s + remaining / avg_speed` when both are known and avg speed above 1 m/s. Climb fields cover the current climb when inside one, else nothing.
  New `FieldId`s appended after `kLastLapTime`, group "Navigation": `kTurnDistance` "turn_distance" "To next turn", `kDistRemaining` "dist_remaining" "Distance left", `kAscentRemaining` "ascent_remaining" "Climbing left", `kEta` "eta" "Arrival", `kClimbRemaining` "climb_remaining" "Climb left", `kClimbAscentLeft` "climb_ascent_left" "Climb gain left". Distances use the existing distance formatting (`kDistance` style, metres below 1 km for turn distance: "250 m" in metric, "0.15 mi"/"800 ft" in imperial using feet below 0.1 mi); ETA uses the time-of-day format with `utc_offset_min`.

- [ ] **Step 1: Failing tests**

```cpp
TEST_CASE("climbs: fixture route has the two climbs")      // 1200 +-50 m at 5 +-0.5 %, 700 +-50 m at 8 +-0.5 %
TEST_CASE("climbs: short ramp and 2% drag are not climbs")
TEST_CASE("climbs: dip of 6 m inside a climb merges")
TEST_CASE("climbs: no elevation gives no climbs")
TEST_CASE("climbs: grade bands")                           // 3.9 ->0, 4 ->1, 7 ->2, 10.1 ->3
TEST_CASE("navigator: engine fills nav fields from fixes") // replay nav_ride 600 s: nav_active, remaining decreases, turn_distance set
TEST_CASE("navigator: eta from average speed")
TEST_CASE("navigator: climb fields inside a climb only")
TEST_CASE("navigator: no route means every nav field is empty")
TEST_CASE("fields: navigation fields format and show -- without a route") // e.g. turn_distance 250 m -> "250" unit "m"; 1500 m -> "1.5" "km"; imperial 80 m -> "260" "ft"
```

- [ ] **Step 2: Run, expect compile failure**
- [ ] **Step 3: Implement; regenerate the catalogue** (`tools/update_editor_catalog.sh`)
- [ ] **Step 4: Run** `ctest --test-dir build --output-on-failure`; expected all pass including `page_editor_catalog_current`
- [ ] **Step 5: Commit** (`feat(nav): climbs, navigator in the ride engine, navigation fields`)

### Task 6: Turn prompter and buzzer

**Files:**
- Create: `core/nav/prompter.hpp`, `core/nav/prompter.cpp`, `hal/buzzer.hpp`
- Test: `tests/test_prompter.cpp`

**Interfaces:**
- Produces:
  ```cpp
  class Buzzer { public: virtual ~Buzzer() = default; virtual void beep(int count) = 0; };
  enum class NavAlert { kNone, kTurn, kOffCourse, kWrongWay, kBackOnCourse, kFinished };
  struct NavPrompt { NavAlert alert = NavAlert::kNone; CueKind kind{}; double distance_m = 0;
                     std::string note; std::optional<CueKind> then_kind; float pointer_deg = 0; };
  // Decides what the floating banner shows and when to beep, from successive snapshots.
  class Prompter {
   public:
    // Returns the beep count for this tick (0, 1 or 2).
    int update(const RideSnapshot& s, Millis now);
    const NavPrompt& prompt() const;
  };
  ```
  Priority: off course, then wrong way, then turn. Turn shows when `turn_distance_m <= 250` and stays until 20 m past the cue (the tracker keeps `next_cue` until `along > dist + 20`). One beep the first tick a cue comes within 250 m; two beeps the first tick it comes within 30 m; each cue beeps at most once per threshold, also when GPS jumps straight to inside 30 m (then only the two-beep). Off course and wrong way beep twice when raised. "Back on course" shows 3 s after off course clears. Finished shows 5 s, one beep. `then_kind` when the cue after is within 100 m of the next. `pointer_deg` = bearing to route minus heading (0 when heading unknown).

- [ ] **Step 1: Failing tests**

```cpp
TEST_CASE("prompter: turn appears at 250 m with one beep, two at 30 m, clears 20 m after")
TEST_CASE("prompter: each threshold beeps once even when distance wobbles around it")  // 251, 249, 252, 248 -> one beep total
TEST_CASE("prompter: gps jump straight to 25 m gives the two beeps only")
TEST_CASE("prompter: off course overrides a turn and beeps twice")
TEST_CASE("prompter: back on course shows for 3 s")
TEST_CASE("prompter: close turns show then")
TEST_CASE("prompter: pointer is relative to heading")       // bearing 90, heading 45 -> 45
TEST_CASE("prompter: nothing without a route")
```

- [ ] **Step 2: Run, expect compile failure**
- [ ] **Step 3: Implement**
- [ ] **Step 4: Run** `./build/tests/hog_tests -tc="prompter*"`, expect pass
- [ ] **Step 5: Commit** (`feat(nav): turn prompter and buzzer interface`)

### Task 7: Floating nav banner on every page

**Files:**
- Create: `ui/nav_banner.hpp`, `ui/nav_banner.cpp`, `ui/cue_icon.hpp`, `ui/cue_icon.cpp` (arrows drawn with `lv_line`/`lv_arc` shapes in a 56x56 box, one per `CueKind`, rotated pointer arrow for off course)
- Modify: `ui/ride_screen.hpp/.cpp` (owns a `NavBanner`, above the fields and lap banner, below nothing), `ui/app.hpp/.cpp` (owns a `Prompter`, optional `Buzzer*` constructor argument after `recorder`, calls `prompter_.update` in `tick` and beeps), `ui/CMakeLists.txt`, `tests/test_ui_smoke.cpp`
- Test: `tests/test_ui_smoke.cpp`

**Interfaces:**
- Consumes: `Prompter`, `NavPrompt`, `Buzzer` (Task 6).
- Produces: `RideScreen::show_nav(const NavPrompt& p, Units units)`, `RideScreen::nav_visible() const`, `RideScreen::nav_text() const` (e.g. "RIGHT 250 m", "OFF COURSE 120 m", "WRONG WAY", "BACK ON COURSE", "FINISH", plus " then LEFT"). Banner: 88 px tall at the top of the page area, full width with 6 px margin and rounded corners, icon left, distance in `hog_num_44`, note or label in `hog_text_18`; accent colour for turns, alert colour for off course and wrong way, success colour for back on course. The lap banner shows below it when both are up. On a page of kind `map` (Task 8) the turn shows in that page's own top strip instead and the floating banner only shows alerts.
  `App(RideEngine&, ThemeMode, int utc_offset_min, std::vector<PageLayout>, Recorder*, Buzzer* buzzer = nullptr)`.

- [ ] **Step 1: Failing UI smoke tests**

```cpp
TEST_CASE("ui: turn banner floats over a data page")   // load fixture route, replay to 250 m before the first right on page RIDE: nav_visible, nav_text starts "RIGHT", page_index unchanged
TEST_CASE("ui: buzzer gets one then two beeps")         // fake Buzzer records counts [1, 2]
TEST_CASE("ui: off course banner replaces the turn and clears")
TEST_CASE("ui: no route, no banner")
```

- [ ] **Step 2: Run, expect failure**
- [ ] **Step 3: Implement; regenerate screenshots only if existing screens change** (they should not: no route in existing shots)
- [ ] **Step 4: Run** `ctest --test-dir build --output-on-failure`, expect all pass
- [ ] **Step 5: Commit** (`feat(ui): floating turn and off-course banner on every page`)

### Task 8: Route, elevation and climb pages

**Files:**
- Create: `ui/route_pages.hpp`, `ui/route_pages.cpp` (`MapView`, `ElevationView`, `ClimbView`), `core/nav/route_geometry.hpp/.cpp` (pure: visible polyline in screen space for a heading, zoom choice, profile sampling)
- Modify: `ui/layout.hpp/.cpp` (`PageKind { kData, kMap, kElevation, kClimb }` in `PageLayout`, templates `map_2`, `elevation_2`, `climb_2` with two bottom fields), `ui/pages_file.hpp/.cpp` (`"kind"` key, default `"data"`), `ui/ride_screen.cpp` (builds a view per page kind; route pages show "No route loaded" without one; when a route is loaded and there is no visible `map` page, a default MAP page is shown first), `tools/page_editor/*` (Task 9 does the editor), `tools/catalog/main.cpp` (catalogue lists kinds)
- Test: `tests/test_route_geometry.cpp`, `tests/test_pages_file.cpp`, `tests/test_ui_smoke.cpp`

**Interfaces:**
- Consumes: `Navigator`, `Climb`, `grade_band` (Task 5).
- Produces:
  ```cpp
  struct ScreenPoint { int x, y; };
  // Route points within the view, rotated so `heading_deg` points up, rider at (w/2, 2h/3).
  // Splits into ridden (before along_m) and ahead parts. At most 400 points per part.
  struct MapGeometry { std::vector<ScreenPoint> ridden, ahead; std::optional<ScreenPoint> next_cue; };
  MapGeometry map_geometry(const Course& c, LatLon rider, float heading_deg, double along_m,
                           double span_m, int w, int h);
  // 300 m within 300 m of a turn, otherwise speed-scaled up to 2000 m (span = clamp(speed*60, 300, 2000)).
  double choose_map_span(std::optional<double> turn_distance_m, std::optional<float> speed_mps);
  // Profile sampled to `columns` heights between from_m and to_m; empty without elevation.
  std::vector<float> sample_profile(const Course& c, double from_m, double to_m, int columns);
  ```
  `PageLayout` gains `PageKind kind = PageKind::kData;`. pages.json: `{"name":"MAP","kind":"map","layout":"map_2","fields":["speed","turn_distance"]}`; an unknown kind is an error and that page is skipped, like an unknown layout. Map page: top strip 64 px (next-turn icon + distance, or "On route"), map area, two fields 80 px at the bottom. Elevation page: profile of the whole route filled in the theme's muted colour, ridden part in accent, position marker, labels for total distance and ascent. Climb page: current or next climb profile coloured per 100 m segment by `grade_band`, header "CLIMB 2 of 2", distance and metres to the top; "No climbs ahead" after the last.

- [ ] **Step 1: Failing tests**

```cpp
TEST_CASE("geometry: rider at lower third, heading up")         // straight route north, heading 0: ahead points have x == w/2, y < 2h/3
TEST_CASE("geometry: heading east rotates the route")            // route going east, heading 90: ahead points go up the screen
TEST_CASE("geometry: points outside the span are dropped and parts capped at 400")
TEST_CASE("geometry: span is 300 m near a turn, up to 2 km when fast")
TEST_CASE("geometry: profile sampling and no-elevation empty")
TEST_CASE("pages: kind map with two fields round-trips; unknown kind is skipped with an error")
TEST_CASE("ui: map page renders with a route and says No route loaded without one")
TEST_CASE("ui: default map page is shown first when a route loads")
```

- [ ] **Step 2: Run, expect failure**
- [ ] **Step 3: Implement**
- [ ] **Step 4: Run** `ctest --test-dir build --output-on-failure`; regenerate the catalogue; expected all pass
- [ ] **Step 5: Commit** (`feat(ui): route map, elevation and climb pages`)

### Task 9: Page editor support for the route pages

**Files:**
- Modify: `tools/page_editor/editor.js`, `editor.css`, `index.html`, `tools/page_editor/test/editor_test.cjs`, `tools/catalog/main.cpp` (adds `kinds` and the three templates), `tools/page_editor/catalog.js`, `docs/page-editor.png` (regenerated)
- Test: `tools/page_editor/test/editor_test.cjs` (ctest `page_editor`)

**Interfaces:**
- Consumes: page kinds and templates from Task 8 via `catalog.js`.
- Produces: "Add page" offers Data, Route map, Elevation, Climb. Route pages preview with a fixed sample drawing (a short route line with a right turn, a sample profile, a sample climb coloured by band) and two editable bottom fields. Saved JSON uses the Task 8 format.

- [ ] **Step 1: Failing editor test**: add a Route map page, set its fields to speed and turn_distance, save; the JSON has `"kind":"map","layout":"map_2"`; loading `tests/fixtures/pages_custom.json` with an added climb page shows it.
- [ ] **Step 2: Run** `ctest --test-dir build -R page_editor --output-on-failure`, expect FAIL
- [ ] **Step 3: Implement; regenerate catalogue and screenshot**
- [ ] **Step 4: Run** `ctest --test-dir build --output-on-failure`, expect all pass
- [ ] **Step 5: Commit** (`feat(editor): add route map, elevation and climb pages`)

### Task 10: Route library and route picker

**Files:**
- Create: `core/nav/route_library.hpp`, `core/nav/route_library.cpp`
- Modify: `ui/app.hpp/.cpp` (Menu action opens the picker; new `AppMode::kRoutePicker`, `AppMode::kRouteReceived`), `ui/choice_screen.hpp/.cpp` (options can have a second line), `tests/test_ui_smoke.cpp`
- Test: `tests/test_route_library.cpp`, `tests/test_ui_smoke.cpp`

**Interfaces:**
- Consumes: `parse_course`, `Course` (Tasks 1 and 2), `Storage` (`hal/storage.hpp`), `RideEngine::set_route` (Task 5).
- Produces:
  ```cpp
  struct RouteEntry { std::string path; std::string name; double length_m = 0; float ascent_m = 0; bool readable = false; };
  class RouteLibrary {
   public:
    explicit RouteLibrary(Storage& st);
    std::vector<RouteEntry> list();                        // routes/*.gpx|*.tcx|*.fit, sorted by name; unreadable files listed with readable=false
    std::optional<Course> load(const std::string& path);
    // Safe, unique path under routes/ for a received file: ASCII letters, digits, '-', '_'
    // kept, spaces to '_', everything else dropped, leading and trailing '_' trimmed,
    // at most 40 chars, "route" if empty,
    // "-2", "-3" before the extension when taken.
    std::string unique_path(std::string_view name, CourseFormat f);
  };
  ```
  `App(..., Buzzer* buzzer, RouteLibrary* routes = nullptr)`. Menu (Power long press) while not mid-choice: picker titled "Routes" listing "name / 82.4 km, 1240 m" (imperial in imperial units), "Stop navigation" first when a route is active, "Can't read" as the second line for unreadable ones (choosing it does nothing). Start loads the route into the engine; Power/Lap move; Lap long press closes. `App::route_received(const std::string& path)` opens "Route received" with the name and distance: "Navigate" / "Later". Allowed mid-ride: the ride keeps recording underneath. `App::active_route_name() const`.

- [ ] **Step 1: Failing tests**

```cpp
TEST_CASE("library: lists routes with distance and ascent, unreadable flagged")   // MemStorage with the fixture gpx, tcx, fit and a junk.gpx
TEST_CASE("library: unique_path sanitizes and never overwrites")                  // Review Focus 4: "Big Loop/../x é" -> "routes/Big_Loopx.gpx"; second time -> "routes/Big_Loopx-2.gpx"; "" -> "routes/route.gpx"
TEST_CASE("ui: menu opens the route picker and Start loads the route")
TEST_CASE("ui: stop navigation clears the route")
TEST_CASE("ui: route received prompt Navigate and Later")
TEST_CASE("ui: menu during a ride keeps recording")
```

- [ ] **Step 2: Run, expect failure**
- [ ] **Step 3: Implement**
- [ ] **Step 4: Run** `ctest --test-dir build --output-on-failure`, expect all pass
- [ ] **Step 5: Commit** (`feat(nav): route library and route picker`)

### Task 11: Bluetooth route transfer protocol

**Files:**
- Create: `core/transfer/crc32.hpp`, `core/transfer/crc32.cpp`, `core/transfer/route_receiver.hpp`, `core/transfer/route_receiver.cpp`, `tools/route_sender/protocol.js` (UMD module usable in the browser and Node), `tools/route_sender/make_frames.cjs` (writes golden frames for a file), `docs/route-transfer-protocol.md`
- Modify: `tests/CMakeLists.txt` (ctest `route_frames` generates frames with Node into the build dir as a fixture setup for `hog_tests`; skips with code 77 if `node` is missing)
- Test: `tests/test_route_receiver.cpp`, `tests/test_crc32.cpp`

**Interfaces:**
- Consumes: `RouteLibrary::unique_path`, `parse_course` (Tasks 1, 2, 10), `Storage`.
- Produces: service UUID `6b1e0001-7a3c-4c1e-9d2a-0c0ffee0a1b2`, control characteristic `6b1e0002-...` (write, notify), data characteristic `6b1e0003-...` (write without response); same suffix for all three.
  Frames, little-endian:
  - control write `0x01 START`: `u32 size, u32 crc32, u8 format (0 gpx, 1 tcx, 2 fit), u8 name_len, name bytes (UTF-8, at most 64)`
  - data write: `u16 seq, payload` (payload up to MTU - 5 bytes)
  - control write `0x02 END`
  - control write `0x03 ABORT`
  - notify `0x10 READY u16 max_payload`, `0x11 ACK u32 bytes_received` (every 4096 bytes and at END), `0x12 DONE u8 name_len name` (saved file name), `0x13 ERROR u8 code u8 msg_len msg`. Codes: 1 too large, 2 bad sequence, 3 size mismatch, 4 bad CRC, 5 not a route file, 6 storage full or write failed, 7 busy, 8 aborted.
  ```cpp
  class RouteReceiver {
   public:
    RouteReceiver(Storage& st, RouteLibrary& lib);
    // Each returns the notifications to send, in order.
    std::vector<std::vector<std::uint8_t>> on_control(std::span<const std::uint8_t> frame, std::uint16_t mtu);
    std::vector<std::vector<std::uint8_t>> on_data(std::span<const std::uint8_t> frame);
    void on_disconnect();                            // drops the partial file
    std::optional<std::string> take_received();      // path of a route saved since the last call
  };
  ```
  The partial file is written to `routes/incoming.part` with `Storage::append`, removed on any error, abort or disconnect; on END it is checked (size, CRC, `parse_course`), then written to `unique_path(name, format)` with `write_atomic` and the part removed. START while a transfer is running answers ERROR 7. `protocol.js` exports `crc32(bytes)`, `startFrame({size, crc, format, name})`, `dataFrames(bytes, maxPayload)`, `endFrame()`, `parseNotification(bytes)`.

- [ ] **Step 1: Failing tests**

```cpp
TEST_CASE("crc32: check value")                                   // crc32("123456789") == 0xCBF43926
TEST_CASE("receiver: golden frames from protocol.js save the route") // for gpx, tcx and fit fixtures: DONE, file equals source bytes, take_received returns the path
TEST_CASE("receiver: acks every 4096 bytes")
TEST_CASE("receiver: bad crc, size mismatch and out-of-order seq give the right error and leave no file")
TEST_CASE("receiver: oversize start is refused")                  // 4 MB + 1 -> ERROR 1
TEST_CASE("receiver: a jpeg sent as gpx is not a route file")
TEST_CASE("receiver: disconnect mid-transfer drops the partial file")
TEST_CASE("receiver: same name twice keeps both")                 // Review Focus 4
TEST_CASE("receiver: start while busy answers busy")
```

- [ ] **Step 2: Run** `ctest --test-dir build --output-on-failure`, expect FAIL (missing headers)
- [ ] **Step 3: Implement C++ and `protocol.js`, write `docs/route-transfer-protocol.md`** (the frame table above, for the Phase 4 radio work and the future iPhone app)
- [ ] **Step 4: Run** `ctest --test-dir build --output-on-failure`, expect all pass
- [ ] **Step 5: Commit** (`feat(transfer): Bluetooth route transfer protocol`)

### Task 12: Route sender web page and GitHub Pages

**Files:**
- Create: `tools/route_sender/index.html`, `tools/route_sender/sender.js`, `tools/route_sender/sender.css`, `tools/route_sender/test/sender_test.cjs`, `tools/route_sender/screenshot.cjs`, `docs/route-sender.png`, `.github/workflows/pages.yml`
- Modify: `tests/CMakeLists.txt` (ctest `route_sender`, skip 77 without Playwright like `page_editor`), `tools/update_editor_catalog.sh` or a new `tools/update_sender_screen.sh` (regenerates `docs/route-sender.png`)
- Test: `tools/route_sender/test/sender_test.cjs`

**Interfaces:**
- Consumes: `protocol.js` (Task 11), the fixture route files.
- Produces: page with Connect (calls `navigator.bluetooth.requestDevice({filters:[{services:[SERVICE_UUID]}]})`), file picker (`.gpx,.tcx,.fit`), preview (name, distance, climbing, the route line on a canvas; parsing GPX/TCX with `DOMParser` and FIT with a minimal reader of record and course messages), Send with a progress bar driven by ACKs, and the device's answer ("Saved as Big_Loop.gpx" or the error message). Without `navigator.bluetooth` it shows: "This browser can't use Bluetooth. On iPhone, open this page in the free Bluefy browser. On Android or a computer, use Chrome." A `?fake=1` query uses an in-page fake device that answers like `RouteReceiver` (used by tests and the screenshot). `pages.yml` publishes `tools/route_sender/` on pushes to `main` with `actions/upload-pages-artifact` and `actions/deploy-pages`.

- [ ] **Step 1: Failing Playwright test**: with `?fake=1`, load `tests/fixtures/nav_route_cues.tcx`, preview shows "ComputerHog test route", "21.0 km"; Send reaches 100% and shows "Saved as"; the fake received frames equal `protocol.js` output; a fake ERROR 5 shows "This file is not a route"; with Bluetooth removed the Bluefy message shows.
- [ ] **Step 2: Run** `ctest --test-dir build -R route_sender --output-on-failure`, expect FAIL
- [ ] **Step 3: Implement; take `docs/route-sender.png`; look at it**
- [ ] **Step 4: Run** `ctest --test-dir build --output-on-failure`, expect all pass
- [ ] **Step 5: Commit** (`feat(sender): web page to send routes over Bluetooth, published to GitHub Pages`)

### Task 13: Simulator navigation, replay test, screenshots, docs

**Files:**
- Modify: `platform/sim/main.cpp` (`--route <file>`, route library on the data dir in interactive mode, a `[beep]` buzzer, `--flow` adds nav shots, new `--nav-check` headless mode), `platform/sim/CMakeLists.txt`, `tools/update_screens.sh`, `tests/test_readme_screens.cmake`, `tests/CMakeLists.txt` (ctest `sim_nav`), `README.md`, `docs/superpowers/specs/2026-12-11-computerhog-design.md`, `.github/workflows/ci.yml` (Node is already present for Playwright; no change unless the sender test needs it)
- Create: `tests/test_sim_nav.cmake`
- Test: ctest `sim_nav`, `readme_screens_current`

**Interfaces:**
- Consumes: everything above.
- Produces: `hog_sim --headless --nav-check --route tests/fixtures/nav_route.gpx --replay tests/fixtures/nav_ride.gpx` prints one line per event (`turn right at 1200 m announced at 950 m`, `off course at ...`, `back on course at ...`, `wrong way at ...`, `finished`) and exits 0 when every cue was announced in order at least 200 m before it and both alerts were raised once and cleared; `sim_nav` runs it. `--flow` with a route adds screenshots `MAP`, `TURN` (turn banner over the RIDE page), `OFFCOURSE`, `ELEVATION`, `CLIMB`, `ROUTES` (picker), `RECEIVED` in both themes to `docs/screens/`.
  README: a "Navigation" section (loading routes, the pages, the banner), a "Send routes from your phone" section (Bluefy on iPhone, Chrome elsewhere, the Pages link once enabled), the new screenshots, the six new fields. Design doc: Phase 3 text gains Bluetooth route transfer and the web sender; later features list the native iPhone app with a Share extension.

- [ ] **Step 1: Write `tests/test_sim_nav.cmake` and register `sim_nav`; run it**

Run: `ctest --test-dir build -R sim_nav --output-on-failure`
Expected: FAIL (`--nav-check` unknown)

- [ ] **Step 2: Implement the simulator changes**
- [ ] **Step 3: Run** `ctest --test-dir build -R sim_nav --output-on-failure`, expect PASS with every cue announced
- [ ] **Step 4: Regenerate screenshots** (`tools/update_screens.sh`), look at every new image in both themes, update README and the design doc
- [ ] **Step 5: Run the whole suite** `cmake -S . -B build -G Ninja && cmake --build build && ctest --test-dir build --output-on-failure`, expect all pass
- [ ] **Step 6: Commit** (`feat(sim): navigation in the simulator, replay check, README screens`), push, check CI, update the PR description with a "Phase 3: navigation" section

### Task 14: Whole-branch review and fix pass

- [ ] Review package from the Phase 3 start commit to HEAD, fresh reviewer on the most capable model with this plan, the spec and this plan's Review Focus.
- [ ] Re-grade findings; fix Critical and Important ones test-first in one pass; ledger minors.
- [ ] Full suite green, push, CI green.
