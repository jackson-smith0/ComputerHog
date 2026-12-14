# ComputerHog: custom firmware for a Geoid CC700 Pro bike computer

## Context

The goal is a road cycling head unit on par with a Garmin Edge or Wahoo ROAM, running firmware written in this repo. Priorities set during planning: compact and practical hardware, a beautiful and easy UI, total hardware spend under $150, and a device good enough to ride daily while also being a fun build.

Research into hackable bike computers (three tracks, Dec 2026) found one clear winner, which was chosen:

**Geoid CC700 Pro, about $76 to $100 new.**
- ESP32-S3 with 16 MB flash and 8 MB PSRAM, about 4 GB eMMC, Airoha AG3352Q GNSS, Wi-Fi, Bluetooth
- 2.8" 240x320 color touchscreen (16 bpp, 143 ppi) plus 3 buttons, 95x56x14 mm, about 105 g, IPX7, Garmin/Wahoo mount compatible
- A closed nRF52810 helper chip owns buttons, power, charging, RTC, barometer and the ANT+ radio, reached over a reverse engineered UART link
- Secure boot and flash encryption read as disabled on two units. Flashes over its own USB-C port with the case closed. Only the app slot is replaced, and stock firmware is backed up and restorable.
- Two open firmware projects already boot on it: `HighwayStar/c606-oss` (C, ESP-IDF, LVGL 9, GPL-3.0-or-later) and `enavarro222/opencc600` (Rust)

Status: design approved 2026-12-11. At approval the repo held only `README.md` and an MIT `LICENSE`.

## Approach

Write our own firmware from a clean architecture, and borrow only the low-level board code that others have already reverse engineered.

- **Stack:** ESP-IDF 5.3+ (FreeRTOS), C++20 for our code, LVGL 9 for the UI, NimBLE for Bluetooth sensors.
- **Why not fork c606-oss wholesale:** it is a proof of concept built around ANT+ and its own UI. The UI and ride logic are where this project wants to be different, so those are written fresh.
- **Why not Rust:** Bluetooth central plus LVGL on ESP32 is far more mature in ESP-IDF, and LVGL gives a desktop simulator for free.
- **Simulator first:** everything above the hardware layer also builds as a desktop app (SDL window at 240x320). Ride logic, navigation and the whole UI are developed and tested there, including replay of real ride files. This means most of the work can start before the device arrives, and I can verify it in this cloud session.

### License
Reusing c606-oss board code (screen init, helper-chip protocol, flash script) requires this repo to move from MIT to **GPL-3.0-or-later**. Approved with the design, since it saves weeks of reverse engineering. The switch happens in Phase 4, in the same change that first brings in GPL code. Phases 0 to 3 contain only original code and MIT/zlib/OFL/public domain dependencies, so the repo stays MIT until then and the choice remains open. If you decide to stay MIT, the board layer gets written from documented hardware facts only, and Phase 4 takes longer.

**Done 2026-12-13:** Jackson chose GPL. The repo is GPL-3.0-or-later from the Phase 4 change that brought in the c606-oss board drivers (`platform/cc700pro/board/`) and `flash_poc.py` (now `tools/device/flash_app.py`).

### Layout

```
core/                 portable C++, no ESP-IDF or LVGL dependencies, unit tested on host
  ride/               metrics engine: speed, distance, timers, ascent, grade, power math
  sensors/            Bluetooth profile parsers: heart rate, speed/cadence, power
  nav/                route model, GPX/TCX/FIT course import, position-on-route, cues, off-course, climbs
  record/             FIT file encoder, laps, auto-pause, crash-safe journaling
  settings/           user profile, zones, data page layouts
hal/                  interfaces: Display, Input, Gnss, BleCentral, Baro, Storage, Power, Clock, Buzzer
ui/                   LVGL 9 theme, widgets, screens. Talks to core through view models only.
platform/sim/         SDL desktop build: keyboard = 3 buttons, mouse = touch, ride replay feeds GPS and sensors,
                      headless mode writes PNG screenshots
platform/cc700pro/    ESP-IDF project: board drivers implementing hal/ for the real device
tools/                backup and flash script (wraps esptool), ride replay fixtures
docs/                 design doc, hardware notes, user guide
```

## Feature scope

This is my proposed answer to "what else should a bike computer do". Edit freely.

**In the first complete version**
- Ride recording to FIT at 1 Hz, auto-pause, manual lap, ride summary screen, crash-safe (a power loss does not lose the ride)
- Bluetooth sensors: heart rate, speed/cadence, power. Scan and pair on device, remembered pairings, auto reconnect, sensor battery level.
- Live metrics: speed (current, average, max), distance, moving and elapsed time, time of day, elevation, ascent and descent, grade, heart rate (current, average, max, zone), cadence, power (instant, 3 s, 10 s, average, max, NP, IF, TSS, kJ), temperature, battery
- Customizable data pages with 1 to 8 fields each
- Navigation: import GPX, TCX and FIT courses. Route line page with heading-up view, turn prompts with beep (from the file's cues where present, computed from route shape for plain GPX such as Strava exports), distance to next turn, off-course alert with a pointer back to the route, distance and climbing remaining.
- Route elevation profile and a climb view (upcoming climbs detected from the route, gradient colored, distance and meters to the top)
- Turn prompts float over every page as a banner, so the rider gets directions on data pages too, not only on the route page
- Routes sent from the phone over Bluetooth: a custom GATT service on the device (start, numbered chunks, end, with acknowledgements every 4 KB and a CRC32 check, files up to 4 MB, see `docs/phone-transfer-protocol.md`) and a web page on GitHub Pages that sends GPX, TCX or FIT files with Web Bluetooth. On iPhone it runs in the Bluefy browser, because Safari's engine (used by every iPhone browser, Chrome included) has no Web Bluetooth; on Android and computers it runs in Chrome.
- Phone sync and automatic Strava upload, the way Garmin does it, with no home Wi-Fi: the same Bluetooth service also lists rides, sends them to the phone with flow control and a CRC32 check, records which are on Strava, and takes `settings.json` and `pages.json` (checked before saving). The phone page pulls new rides when it is opened and uploads them to Strava (gzipped FIT) through a small relay on the rider's own Cloudflare account, which holds the Strava app secret for the token swap. A ride Strava reports as a duplicate counts as synced.
- Buttons-first controls that work with gloves and rain; touch as an extra (swipe between pages)
- Light theme for sun, dark theme for night, backlight control, sleep and wake

**Later, after the above is solid**
- Offline street map under the route (Mapsforge format, already shown to work on this exact device)
- Structured workouts with target gauge
- ANT+ extras through the helper chip: electronic shifting, rear radar
- Pulling routes straight from Strava and RideWithGPS accounts over Wi-Fi
- A native iPhone app with a Share extension, so a route goes from the Strava or RideWithGPS app to the device in one tap, and rides sync to Strava in the background after a ride like Garmin Connect (needs a Mac with Xcode to build). It speaks the same transfer protocol as the web page.
- Wi-Fi web page served by the device (upload routes, download rides, edit settings and data pages) and USB drive mode

**Not planned**
- On-device rerouting, phone notifications, live tracking

## UI direction

- 240x320 portrait at 143 ppi, the same class as a Garmin Edge 840, so the design leans on large tabular numerals, strong contrast and very little chrome
- Color used with purpose: heart rate and power zones, gradient on climbs, alerts
- Every screen reachable with the three buttons alone
- You review real rendered screens early: Phase 1 ends with simulator screenshots of the ride pages for you to react to before the look is locked in

## Phases

Each phase gets its own detailed task plan (superpowers:writing-plans) and is built test-first. Phases 1 to 3 need no hardware.

0. **Foundation.** Commit the design doc to `docs/superpowers/specs/2026-12-11-computerhog-design.md`. CMake scaffolding, host test runner, GitHub Actions for host tests and the simulator build. (The license switch and the `idf.py` firmware CI job move to Phase 4, when there is GPL code and an ESP-IDF project to build.)
1. **Ride engine, simulator, UI foundation.** `core/ride`, `core/sensors` parsers, `hal/` interfaces, SDL simulator with ride replay, theme and data pages. Ends with screenshots for your review.
2. **Recording.** FIT encoder, laps, auto-pause, journaling, ride summary, settings storage.
3. **Navigation.** Course import, route page, cues, floating turn prompts, off-course and wrong-way alerts, elevation profile, climb view, route list, the Bluetooth route transfer protocol (host-tested; the radio comes in Phase 4) and the web route sender.
4. **Hardware bring-up** (needs the device and your computer for USB). Verify the chip and back up stock firmware, then display, touch, buttons, backlight, GNSS, helper-chip link (keys, battery, barometer, power off, buzzer), eMMC. First GPS-only ride.
5. **Bluetooth sensors on device.** NimBLE central, pairing screens, reconnect behavior.
6. **Phone sync and Strava upload.** Rides to the phone page over Bluetooth and on to Strava through the relay, settings and pages from the phone, and a simulator bridge so the whole path runs on a computer before the radio exists. Wi-Fi web page and USB drive mode moved to Later.
7. **Power and polish.** Sleep, battery estimate, watchdog and recovery, long-ride soak tests.

## Buying and first-contact checklist (you)

- Buy the Geoid CC700 Pro from a seller with returns (Amazon US was $76.49 on Nov 26, 2026; geoid.com lists $99.99)
- Before any flashing, with the device plugged in over USB-C: confirm esptool reports 8 MB embedded PSRAM and that secure boot and flash encryption are off, then take a full 16 MB backup. If a unit arrives locked, return it.
- Known quirks to expect: barometer data only starts after one long press of the power key following a reset; holding all three buttons hard-resets the device and is the recovery path.

## Reuse

- `HighwayStar/c606-oss`: `docs/HARDWARE.md` (pin map, panel bus, helper-chip frame format `A5 N 6F DIR TYPE CMD payload CRC16/XMODEM`), `docs/FLASHING.md`, `flash_poc.py` (backup and restore flow), board drivers under `main/`
- `enavarro222/opencc600`: `docs/CC700PRO.md`, `docs/NRF_FIRMWARE.md`, `docs/POWER.md`, `docs/REVERSE_NOTES.md` for barometer (SPL06-001) decoding and power behavior
- ESP-IDF components: `esp_lcd` (ST7789 on 8-bit i80), NimBLE host, SDMMC for eMMC (later: `esp_http_server` and TinyUSB mass storage for the Wi-Fi page and USB drive mode)
- LVGL 9 SDL driver for the simulator
- FIT protocol written from the public specification (own minimal encoder)

## Risks

- Sun readability of this panel is disputed (average contrast per reviewers). Mitigated by a high-contrast light theme; judged for real in Phase 4.
- Battery life under custom firmware is unmeasured. Stock is 12 to 25 hours; ours depends on the power work in Phase 7.
- The helper chip is closed and cannot be reflashed. Anything it gates (barometer start, RTC set) has to work within its protocol.
- Evidence rests on one or two units per claim, and a later production batch could ship locked. The first-contact checklist catches this before any risk is taken.
- Flashing may void the warranty.

## Verification

- **Host unit tests** (`ctest`): metrics checked against known rides, FIT output decoded by an independent parser (Python `fitparse` and the Garmin FIT CSV tool), GPX/TCX/FIT import fixtures, cue generation and off-course cases
- **Simulator**: replay a recorded ride at speed, run headless, and inspect the PNG screenshots of every screen. I can do this in the cloud session and send you the images.
- **Firmware build**: `idf.py build` for the `esp32s3` target in CI on every push
- **On device** (you, with USB): per-phase checklist starting with backup and restore of stock firmware, then a real ride compared side by side against your current head unit or a Strava phone recording (distance, elevation, average power within a small tolerance), and a FIT upload that Strava accepts
