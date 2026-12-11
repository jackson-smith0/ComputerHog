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

Keys stand in for the three buttons:

| Key | Button | Short press | Long press (hold 1 s) |
|---|---|---|---|
| `1` | Power | Next page | Menu (not yet) |
| `2` | Lap | Lap during a ride, previous page otherwise | Light or dark theme |
| `3` | Start | Start, pause or resume | Stop and save the ride |

Swiping left or right with the mouse also changes pages. `Esc` quits.

Headless mode writes PNG screenshots of every page in both themes at the given ride seconds:

```bash
./build/platform/sim/hog_sim --headless --at 300,900,1230 --out out/screens
```
