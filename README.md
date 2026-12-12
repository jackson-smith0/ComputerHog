# ComputerHog

Open source firmware for a road cycling GPS bike computer. It targets the Geoid CC700 Pro, an inexpensive
ESP32-S3 head unit with a 2.8" color touchscreen, and aims to match the core features of industry standard bike computers: route navigation, Bluetooth heart rate, power and speed/cadence sensors, live ride metrics and
FIT recording, with a clean, readable interface.

Everything above the hardware layer also builds as a desktop simulator, so ride logic and the UI can be
developed and tested without the device.

Design: [docs/superpowers/specs/2026-12-11-computerhog-design.md](docs/superpowers/specs/2026-12-11-computerhog-design.md)

## Screens

The current UI, rendered by the simulator 15 minutes into the built-in test ride (2x scale). These images
are regenerated with `tools/update_screens.sh`, and CI fails if they no longer match what the UI renders.
The check compares PNG bytes, which depend on the floating-point maths of the machine that drew them:
regenerate them on x86-64 Linux, as CI uses. Images made on macOS or an ARM machine can differ by a
pixel and fail the check.

| RIDE | POWER | CLIMB | TIME |
|---|---|---|---|
| <img src="docs/screens/RIDE-light-900s.png" width="180" alt="Ride page, light theme"> | <img src="docs/screens/POWER-light-900s.png" width="180" alt="Power page, light theme"> | <img src="docs/screens/CLIMB-light-900s.png" width="180" alt="Climb page, light theme"> | <img src="docs/screens/TIME-light-900s.png" width="180" alt="Time page, light theme"> |
| <img src="docs/screens/RIDE-dark-900s.png" width="180" alt="Ride page, dark theme"> | <img src="docs/screens/POWER-dark-900s.png" width="180" alt="Power page, dark theme"> | <img src="docs/screens/CLIMB-dark-900s.png" width="180" alt="Climb page, dark theme"> | <img src="docs/screens/TIME-dark-900s.png" width="180" alt="Time page, dark theme"> |

Lap, end of ride and ride summary (laps at 5 and 10 minutes, saved at 15 minutes):

| Lap | End ride? | Summary | Laps |
|---|---|---|---|
| <img src="docs/screens/LAP-light.png" width="180" alt="Lap banner"> | <img src="docs/screens/END-light.png" width="180" alt="Save, discard or resume prompt"> | <img src="docs/screens/SUMMARY-light.png" width="180" alt="Ride summary"> | <img src="docs/screens/LAPS-light.png" width="180" alt="Ride summary scrolled to the laps"> |
| <img src="docs/screens/LAP-dark.png" width="180" alt="Lap banner, dark theme"> | <img src="docs/screens/END-dark.png" width="180" alt="Save, discard or resume prompt, dark theme"> | <img src="docs/screens/SUMMARY-dark.png" width="180" alt="Ride summary, dark theme"> | <img src="docs/screens/LAPS-dark.png" width="180" alt="Ride summary scrolled to the laps, dark theme"> |

Navigation, riding the test route (a turn, off course, a climb, the route list and a route sent from the phone):

| Map | Turn | Off course | Route received |
|---|---|---|---|
| <img src="docs/screens/MAP-light.png" width="180" alt="Route map 200 m before a right turn"> | <img src="docs/screens/TURN-light.png" width="180" alt="Turn banner floating over the ride page"> | <img src="docs/screens/OFFCOURSE-light.png" width="180" alt="Off course banner with an arrow back to the route"> | <img src="docs/screens/RECEIVED-light.png" width="180" alt="Route received prompt"> |
| <img src="docs/screens/MAP-dark.png" width="180" alt="Route map, dark theme"> | <img src="docs/screens/TURN-dark.png" width="180" alt="Turn banner, dark theme"> | <img src="docs/screens/OFFCOURSE-dark.png" width="180" alt="Off course banner, dark theme"> | <img src="docs/screens/RECEIVED-dark.png" width="180" alt="Route received prompt, dark theme"> |

| Elevation | Climb | Routes |
|---|---|---|
| <img src="docs/screens/ELEVATION-light.png" width="180" alt="Whole route elevation profile"> | <img src="docs/screens/CLIMB-light.png" width="180" alt="Current climb coloured by gradient"> | <img src="docs/screens/ROUTES-light.png" width="180" alt="Route list"> |
| <img src="docs/screens/ELEVATION-dark.png" width="180" alt="Elevation profile, dark theme"> | <img src="docs/screens/CLIMB-dark.png" width="180" alt="Climb page, dark theme"> | <img src="docs/screens/ROUTES-dark.png" width="180" alt="Route list, dark theme"> |

## Navigation

Export a route from Strava or RideWithGPS as GPX, TCX or FIT and put it in the `routes/` folder (or send it
from your phone, below). Hold **Power** to open the route list, then pick a route with **Start**. The list
shows each route's distance and climbing; "Stop navigation" ends the current one.

- **Turns.** TCX and FIT courses and RideWithGPS GPX files with cues carry their own turn list. Strava GPX
  files have none, so the device finds the turns from the route's shape (left, right, slight, sharp,
  U-turn), without street names.
- **Turn prompts float over every page.** 250 m before a turn a banner shows the arrow and distance with one
  beep, then two beeps at 30 m. When two turns are close it adds "then" and the next arrow. On the map
  page the turn shows in the map's own strip instead, so the route stays visible.
- **Off course.** More than 50 m from the route for 5 seconds shows a red banner with the distance and an
  arrow back to the route. Riding back within 30 m shows "Back on course". Riding the route backwards for
  100 m shows "Wrong way".
- **Route pages.** A heading-up map that zooms in near turns and out on long straights, a whole-route
  elevation profile, and a climb page with the current or next climb coloured by gradient. When a route is
  loaded and your pages have no map page, one is added first for that ride. Add, move or hide these pages
  in the page editor like any other.
- **New fields** for any page: distance to the next turn (TURN), distance left on the route (TO GO),
  climbing left on the route (ASC LEFT), arrival time at your moving average speed (ARRIVE), distance to the
  top of the climb (CLIMB LEFT) and climbing left on it (CLIMB GAIN). They show "--" with no route.

## Send routes from your phone

The route sender is a web page that sends a route file to the bike computer over Bluetooth. Download the
route from the Strava or RideWithGPS app to Files, open the page, tap **Connect**, choose the file, check
the preview and tap **Send**. The device saves it and asks whether to navigate it now. During a ride the
question keeps out of the way: a short **Start** or **Lap** closes it and pauses or laps as usual, **Power**
moves between Navigate and Later and holding **Start** chooses. To end the ride, close the question first,
then hold **Start**. It closes by itself after 10 seconds.

<img src="docs/route-sender.png" width="300" alt="The route sender page after sending a route">

- **iPhone:** use the free Bluefy browser from the App Store. Safari and Chrome on iPhone can't use
  Bluetooth from a web page.
- **Android or a computer:** use Chrome.
- **Where:** once GitHub Pages is turned on for this repository (Settings, Pages, Source: GitHub Actions),
  the page is at `https://jackson-smith0.github.io/ComputerHog/` and the page editor at `/editor/`. Until
  then, open `tools/route_sender/index.html` from a copy of the repository on a computer.

The phone talks to the device with a small protocol of its own, described in
[docs/route-transfer-protocol.md](docs/route-transfer-protocol.md). Routes never leave your phone and the
device. A native iPhone app with a Share button from the Strava and RideWithGPS apps is planned.

## Recording rides

Rides are saved as FIT files, the format Garmin and Wahoo use, so Strava, TrainingPeaks and
intervals.icu accept them. Each ride lands in `rides/` named after its start time, for example
`rides/2026-06-14-070000.fit`.

- **Lap** during a ride starts a new lap and shows the previous lap's time for 3 seconds.
- **Holding Start** asks Save ride, Discard or Resume, so a mis-press can't end a ride. Discard asks again.
- After saving, a summary shows the ride's totals and a table of laps.
- **Power cuts** lose at most the last 10 seconds. The ride is written as it happens, and an unfinished
  ride is closed and saved the next time the device (or simulator) starts.

## Settings

Settings live in `settings.json` next to the rides. Every key is optional; a bad value is reported and
replaced by its default. For now the file is edited by hand; a later version edits it from the Wi-Fi
web page.

| Key | Default | Meaning |
|---|---|---|
| `version` | `1` | File format version |
| `units` | `"metric"` | `"metric"` or `"imperial"` |
| `theme` | `"light"` | `"light"` or `"dark"`; a long press of Lap switches it and saves it |
| `utc_offset_min` | `0` | Local time offset from UTC in minutes, -720 to 840 |
| `ftp_w` | `250` | Functional threshold power in watts, 50 to 600 |
| `max_hr` | `190` | Maximum heart rate, 100 to 230 |
| `hr_zones_pct` | `[60, 70, 80, 90]` | Top of heart rate zones 1 to 4, in % of max HR |
| `power_zones_pct` | `[55, 75, 90, 105, 120, 150]` | Top of power zones 1 to 6, in % of FTP |
| `wheel_mm` | `2105` | Wheel circumference for a speed sensor, 1000 to 2500 |
| `auto_pause` | `true` | Pause the timer when you stop |
| `auto_pause_kmh` | `3.6` | Speed below which auto-pause starts, 1 to 15 km/h |

```json
{ "version": 1, "units": "metric", "ftp_w": 280, "max_hr": 182, "utc_offset_min": -300 }
```

## Customize your pages

Open `tools/page_editor/index.html` in any browser, straight from disk. Choose how many pages you want, a
layout for each page (1 to 8 fields from 10 tuned layouts), and the metric in each field. The preview uses
the device's own layout rules, fonts and colours, so what you see is what the screen shows. Save writes a
`pages.json` file.

<img src="docs/page-editor.png" width="720" alt="The page editor with the RIDE page selected">

Load the file in the simulator to try it:

```bash
./build/platform/sim/hog_sim --pages pages.json
```

If a page in the file has a problem (an unknown field, the wrong number of fields for its layout), that
page is skipped and the reason is printed. If no usable page is left, the default pages are shown. Later
the device will serve this editor over home Wi-Fi and read the file itself.

## Build and test (host)

Requires CMake 3.24+, Ninja and a C++20 compiler. The simulator also needs SDL2 (`libsdl2-dev`).

```bash
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
```

## Simulator

`hog_sim` runs the real UI in a 240x320 window (shown at 2x) and replays a GPX ride through the ride
engine as if GPS and sensors were live. With no `--replay` it plays a built-in 30-minute test ride.

```bash
./build/platform/sim/hog_sim --replay my_ride.gpx --rate 10 --theme dark
```

To navigate while replaying, give it a route. The test route and a ride along it (with one wrong turn and
a stretch the wrong way) are in `tests/fixtures/`; beeps print as `[beep]`:

```bash
./build/platform/sim/hog_sim --route tests/fixtures/nav_route.gpx --replay tests/fixtures/nav_ride.gpx --rate 10
```

Routes in the data folder's `routes/` appear in the route list (hold `1`). To check navigation without a
window, `--nav-check` prints every announcement and alert and fails if a turn was missed:

```bash
./build/platform/sim/hog_sim --headless --nav-check --route tests/fixtures/nav_route.gpx --replay tests/fixtures/nav_ride.gpx
```

The simulator keeps its files in a data folder, `hog_data` unless `--data-dir` says otherwise:
`settings.json`, `pages.json` (from the page editor), routes in `routes/` and the recorded rides in
`rides/`.

To record the whole test ride without a window, with laps every 10 minutes:

```bash
./build/platform/sim/hog_sim --headless --record --data-dir out/data
```

Keys stand in for the three buttons:

| Key | Button | Short press | Long press (hold 1 s) |
|---|---|---|---|
| `1` | Power | Next page | Route list |
| `2` | Lap | Lap during a ride, previous page otherwise | Light or dark theme |
| `3` | Start | Start, pause or resume | End the ride: Save, Discard or Resume |

Swiping left or right with the mouse also changes pages. `Esc` quits.

Headless mode writes PNG screenshots of every page in both themes at the given ride seconds
(`--flow` adds the lap, end of ride and summary screens, and with `--route` and `--nav-replay` the
navigation screens):

```bash
./build/platform/sim/hog_sim --headless --at 300,900,1230 --out out/screens
```
