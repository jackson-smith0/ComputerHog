# ComputerHog

Open source firmware for a road cycling GPS bike computer. It targets the Geoid CC700 Pro, an inexpensive
ESP32-S3 head unit with a 2.8" color touchscreen, and aims to match the core features of a Garmin Edge or
Wahoo ROAM: route navigation, Bluetooth heart rate, power and speed/cadence sensors, live ride metrics and
FIT recording, with a clean, readable interface.

Everything above the hardware layer also builds as a desktop simulator, so ride logic and the UI can be
developed and tested without the device.

Design: [docs/superpowers/specs/2026-12-11-computerhog-design.md](docs/superpowers/specs/2026-12-11-computerhog-design.md)

## Screens

The current UI, rendered by the simulator 15 minutes into the built-in test ride (2x scale). These images
are regenerated with `tools/update_screens.sh`, and CI fails if they no longer match what the UI renders.

| RIDE | POWER | CLIMB | TIME |
|---|---|---|---|
| <img src="docs/screens/RIDE-light-900s.png" width="180" alt="Ride page, light theme"> | <img src="docs/screens/POWER-light-900s.png" width="180" alt="Power page, light theme"> | <img src="docs/screens/CLIMB-light-900s.png" width="180" alt="Climb page, light theme"> | <img src="docs/screens/TIME-light-900s.png" width="180" alt="Time page, light theme"> |
| <img src="docs/screens/RIDE-dark-900s.png" width="180" alt="Ride page, dark theme"> | <img src="docs/screens/POWER-dark-900s.png" width="180" alt="Power page, dark theme"> | <img src="docs/screens/CLIMB-dark-900s.png" width="180" alt="Climb page, dark theme"> | <img src="docs/screens/TIME-dark-900s.png" width="180" alt="Time page, dark theme"> |

Lap, end of ride and ride summary (laps at 5 and 10 minutes, saved at 15 minutes):

| Lap | End ride? | Summary | Laps |
|---|---|---|---|
| <img src="docs/screens/LAP-light.png" width="180" alt="Lap banner"> | <img src="docs/screens/END-light.png" width="180" alt="Save, discard or resume prompt"> | <img src="docs/screens/SUMMARY-light.png" width="180" alt="Ride summary"> | <img src="docs/screens/LAPS-light.png" width="180" alt="Ride summary scrolled to the laps"> |
| <img src="docs/screens/LAP-dark.png" width="180" alt="Lap banner, dark theme"> | <img src="docs/screens/END-dark.png" width="180" alt="Save, discard or resume prompt, dark theme"> | <img src="docs/screens/SUMMARY-dark.png" width="180" alt="Ride summary, dark theme"> | <img src="docs/screens/LAPS-dark.png" width="180" alt="Ride summary scrolled to the laps, dark theme"> |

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

The simulator keeps its files in a data folder, `hog_data` unless `--data-dir` says otherwise:
`settings.json`, `pages.json` (from the page editor) and the recorded rides in `rides/`.

To record the whole test ride without a window, with laps every 10 minutes:

```bash
./build/platform/sim/hog_sim --headless --record --data-dir out/data
```

Keys stand in for the three buttons:

| Key | Button | Short press | Long press (hold 1 s) |
|---|---|---|---|
| `1` | Power | Next page | Menu (not yet) |
| `2` | Lap | Lap during a ride, previous page otherwise | Light or dark theme |
| `3` | Start | Start, pause or resume | End the ride: Save, Discard or Resume |

Swiping left or right with the mouse also changes pages. `Esc` quits.

Headless mode writes PNG screenshots of every page in both themes at the given ride seconds
(`--flow` adds the lap, end of ride and summary screens):

```bash
./build/platform/sim/hog_sim --headless --at 300,900,1230 --out out/screens
```
