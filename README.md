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

Home, settings and switching off. While the unit starts, Sir Loin waves from the startup screen (one
3 second wave, longer if starting takes longer). Then comes home: tap **Ride**, **Routes** or **Settings** (or move
with **Lap** and choose with **Start**). Settings sets the brightness, theme, date and time, joins Wi-Fi networks, installs firmware updates over Wi-Fi and turns the device off. Date and time
picks the time zone (summer time follows by itself), a 12 or 24-hour clock, and whether the time comes
from GPS. With GPS time off, Set by hand moves the clock with - and + buttons. The unit's own clock can't
be written, so the device saves how far it is off instead.

A short press of **Power** puts the display to sleep (backlight off). Any button or a tap on the glass
wakes it, and that press or tap does nothing else, so a ride can't be paused, lapped or ended on a dark
screen. With no ride running, the display also sleeps after a minute without a touch or press. During a
ride, a display woken by a tap goes dark again after a minute without input (so rain can't keep it lit),
unless a button is pressed. During a ride, a turn or off-course cue lights a sleeping display for 15
seconds. Holding
**Power** anywhere asks before switching off, even on a dark screen, and saves a ride that is open.
During a ride, swipe down from the top of the screen for the ride menu: routes, sensors, brightness and
theme, while the ride keeps recording. Start and Lap still pause and lap (and close the menu), and it
closes by itself after 10 seconds, as "Turn off?" does.

| Starting | Home | Home, dark | Settings | Turn off? | Ride menu |
|---|---|---|---|---|---|
| <img src="docs/screens/SPLASH-dark.png" width="150" alt="Startup screen with Sir Loin waving"> | <img src="docs/screens/HOME-light.png" width="150" alt="Home screen with Ride, Routes and Settings"> | <img src="docs/screens/HOME-dark.png" width="150" alt="Home screen, dark theme"> | <img src="docs/screens/SETTINGS-dark.png" width="150" alt="Settings list"> | <img src="docs/screens/TURNOFF-dark.png" width="150" alt="Turn off question"> | <img src="docs/screens/MENU-dark.png" width="150" alt="Ride menu opened by a swipe down"> |

| Date and time | Set by hand |
|---|---|
| <img src="docs/screens/DATETIME-dark.png" width="150" alt="Date and time settings"> | <img src="docs/screens/SETTIME-dark.png" width="150" alt="Setting the date and time by hand"> |

Wi-Fi and updates ([tools/ota/README.md](tools/ota/README.md)): the radio is on only in Settings, never
during a ride. Updates come from the latest GitHub release or from a computer on the same network
(`tools/ota/push.py`), must be signed with your key and newer than the version running, and roll
back by themselves if the new firmware does not start.

| Wi-Fi | Password | Updates | Wi-Fi, light |
|---|---|---|---|
| <img src="docs/screens/WIFI-dark.png" width="150" alt="Wi-Fi networks, one joined"> | <img src="docs/screens/PASSWORD-dark.png" width="150" alt="On-screen keyboard for a Wi-Fi password"> | <img src="docs/screens/UPDATES-dark.png" width="150" alt="Updates offering a newer release"> | <img src="docs/screens/WIFI-light.png" width="150" alt="Wi-Fi networks, light theme"> |

Ride pages (swipe left or right to change page):

| RIDE | POWER | CLIMB | TIME |
|---|---|---|---|
| <img src="docs/screens/RIDE-light-900s.png" width="180" alt="Ride page, light theme"> | <img src="docs/screens/POWER-light-900s.png" width="180" alt="Power page, light theme"> | <img src="docs/screens/CLIMB-light-900s.png" width="180" alt="Climb page, light theme"> | <img src="docs/screens/TIME-light-900s.png" width="180" alt="Time page, light theme"> |
| <img src="docs/screens/RIDE-dark-900s.png" width="180" alt="Ride page, dark theme"> | <img src="docs/screens/POWER-dark-900s.png" width="180" alt="Power page, dark theme"> | <img src="docs/screens/CLIMB-dark-900s.png" width="180" alt="Climb page, dark theme"> | <img src="docs/screens/TIME-dark-900s.png" width="180" alt="Time page, dark theme"> |

Editing the data screens on the unit: hold a field on a ride page (before a ride), pick **Edit this
screen** in the ride menu, or go to Settings > Data screens. Tap a field to change its metric or its
zone colour, and use Layout, Hide and + Screen below the page; swipe to move between screens. Heart
rate and power can be coloured by zone (Gauge for heart rate, Fill, Bar, Number or Off), with the
zones from Settings > Zones (FTP and max heart rate). Changes are saved to `pages.json` when you tap
Done. Mid-ride Start and Lap still pause and lap, and close the editor.

| Edit a screen | Pick a metric | Zone colour | Layout | Zones |
|---|---|---|---|---|
| <img src="docs/screens/EDIT-dark.png" width="150" alt="Ride page in edit mode, fields outlined"> | <img src="docs/screens/PICKER-dark.png" width="150" alt="Metric picker with group icons"> | <img src="docs/screens/ZONESTYLE-dark.png" width="150" alt="Zone colour choices for heart rate"> | <img src="docs/screens/LAYOUTS-dark.png" width="150" alt="Layout choices"> | <img src="docs/screens/ZONES-dark.png" width="150" alt="FTP and max heart rate settings"> |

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

The MAP screen (second by default) shows the streets around you even without a route, heading up,
when map files are on the unit. Loading a route brings it up with the route and the next turn. It has
two layouts: the map with two fields, or a shorter map with four; pick one with Layout in the editor.

| Map, no route | Map and 4 fields | Map, no route, light | Map and 4, light |
|---|---|---|---|
| <img src="docs/screens/FREEMAP-dark.png" width="180" alt="Streets around the rider with no route loaded"> | <img src="docs/screens/MAP4-dark.png" width="180" alt="Route map with four fields under it"> | <img src="docs/screens/FREEMAP-light.png" width="180" alt="Streets with no route, light theme"> | <img src="docs/screens/MAP4-light.png" width="180" alt="Route map with four fields, light theme"> |

Bluetooth sensors (Settings, then **Sensors**, or **Sensors** in the ride menu): a symbol for each paired
sensor (a heart for heart rate, a lightning bolt for power, a chainring for speed and cadence), filled in
orange while connected, with its battery or state underneath. The **+** lists the sensors it hears; tap
one to pair it.

| Sensors | Add sensor | Sensors, dark | Add sensor, dark |
|---|---|---|---|
| <img src="docs/screens/SENSORS-light.png" width="180" alt="Paired sensors with their state and battery"> | <img src="docs/screens/ADDSENSOR-light.png" width="180" alt="Sensors found while searching"> | <img src="docs/screens/SENSORS-dark.png" width="180" alt="Paired sensors, dark theme"> | <img src="docs/screens/ADDSENSOR-dark.png" width="180" alt="Sensors found while searching, dark theme"> |

| Elevation | Climb | Routes |
|---|---|---|
| <img src="docs/screens/ELEVATION-light.png" width="180" alt="Whole route elevation profile"> | <img src="docs/screens/CLIMB-light.png" width="180" alt="Current climb coloured by gradient"> | <img src="docs/screens/ROUTES-light.png" width="180" alt="Route list"> |
| <img src="docs/screens/ELEVATION-dark.png" width="180" alt="Elevation profile, dark theme"> | <img src="docs/screens/CLIMB-dark.png" width="180" alt="Climb page, dark theme"> | <img src="docs/screens/ROUTES-dark.png" width="180" alt="Route list, dark theme"> |

| Route details | How to start | Delete route? |
|---|---|---|
| <img src="docs/screens/ROUTE-light.png" width="180" alt="A route's drawing, distance, climbing, turns and buttons"> | <img src="docs/screens/STARTWAY-light.png" width="180" alt="Go to start, Join nearest point or Just start"> | <img src="docs/screens/DELROUTE-light.png" width="180" alt="Delete route question with Keep highlighted"> |
| <img src="docs/screens/ROUTE-dark.png" width="180" alt="Route details, dark theme"> | <img src="docs/screens/STARTWAY-dark.png" width="180" alt="How to start, dark theme"> | <img src="docs/screens/DELROUTE-dark.png" width="180" alt="Delete route question, dark theme"> |

## Bluetooth sensors

Heart rate straps, power meters and speed or cadence sensors that speak standard Bluetooth LE pair on the
device itself. Open **Settings**, then **Sensors** (or swipe down during a ride), tap **Add sensor**, wake
the sensor (put the strap on, spin the crank or the wheel) and tap it when it shows up. Paired sensors are
kept in `sensors.json` and connect by themselves whenever they are heard, at start and after a dropout
mid-ride. One heart rate strap and one power meter are used at a time (pairing another replaces it); speed
and cadence can be two separate sensors. A power meter that also reports cadence gives cadence too. Tap a
paired sensor to forget it. Heart rate, power, cadence and wheel speed go to the ride pages and into the
saved FIT file. ANT+ is not supported: the unit's ANT+ radio sits in the closed helper chip.

## Navigation

Export a route from Strava or RideWithGPS as GPX, TCX or FIT and put it in the `routes/` folder (or send it
from your phone, below). Tap **Routes** on the home screen (or swipe down from the top during a ride and
tap **Routes**). The list puts the route you're following first, then the rest by how far away they
start, each with a small drawing, its distance and climbing. Tap a route (or move with **Lap** and open
with **Start**) for its details: a drawing with you on it when you're close, distance, climbing, turns and
the elevation profile coloured by gradient. **Navigate** follows it and starts the ride if none is open;
on the route you're following the button is **Stop navigating**. **Delete** asks first, with Keep
highlighted. Hold **Lap** to go back.

- **Getting to the route.** More than 200 m from the route, Navigate asks how to start: **Go to start**
  or **Join nearest point** show an arrow and the straight-line distance on the banner (TO START or TO
  ROUTE) until you're within 40 m, then the route takes over; **Just start** goes straight to the route
  prompts. The unit can't plan a road route there yet.

- **Turns.** TCX and FIT courses and RideWithGPS GPX files with cues carry their own turn list. Strava GPX
  files have none, so the device finds the turns from the route's shape (left, right, slight, sharp,
  U-turn), without street names.
- **Turn prompts float over every page.** 250 m before a turn a banner shows the arrow and distance. About
  15 seconds before the turn (100 to 400 m, by your speed) the unit plays its turn sound, then two quick
  beeps about 4 seconds before it (20 to 60 m). When two turns are close it adds "then" and the next arrow.
  On the map page the turn shows in the map's own strip instead, so the route stays visible.
- **Sounds.** The CC700 Pro's buzzer also sounds when you leave the route or ride it the wrong way, at the
  end of a route, when the ride pauses or resumes (auto-pause too), and when you end a ride.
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
- **Street maps.** With a Mapsforge `.map` file in `computerhog/maps/` the map page draws the streets,
  paths, parks and water under the route. Free maps of each US state and country are at
  [download.mapsforge.org](https://download.mapsforge.org/maps/v5/) (Massachusetts is about 200 MB). To
  copy one on, open **Settings**, then **USB drive**: the unit shows up on your computer as a disk. Put the
  file in `computerhog/maps`, eject the disk, and choose **Done**; the unit restarts with the new map.

## Sync rides to Strava

Rides reach Strava the way they do from a Garmin: through your phone, with no home Wi-Fi needed.

1. Finish a ride. The summary says "Open the ComputerHog page on your phone to upload to Strava".
2. Open the ComputerHog page on your phone. It reconnects to the device by itself (or after one tap on
   **Connect**), copies every ride Strava doesn't have yet over Bluetooth, checks each copy and uploads it.
3. When Strava has the ride, the device marks it as synced and the summary says "Uploaded to Strava".
   A ride Strava already has counts as synced too, so nothing is uploaded twice. If an upload fails, the
   ride stays on the list with a **Retry** button and is tried again the next time the page opens.

| Rides tab | Device after a sync |
|---|---|
| <img src="docs/phone-rides.png" width="300" alt="The phone page's Rides tab with two rides on Strava"> | <img src="docs/screens/SYNCED-light.png" width="240" alt="Ride summary saying Uploaded to Strava"> |

**One-time Strava setup.** Strava only lets an app swap its sign-in code for a token from a server that
holds the app's secret, so a tiny relay runs on your own free Cloudflare account. It holds the secret,
passes uploads through and stores nothing. [docs/strava-setup.md](docs/strava-setup.md) walks through it:
create a Strava API app, deploy the relay with one command, then paste the relay address into the page,
tap **Set up Strava** and then **Connect Strava**. The page reads the Client ID from the relay.

**On iPhone** use the Bluefy browser (see below). An iPhone web page can't run in the background, so rides
upload when you open the page, not on their own after a ride. A native iPhone app could do that later.

**Try it without the device.** The simulator can stand in for the bike computer over a local WebSocket:

```bash
./build/platform/sim/hog_sim --headless --record --data-dir hog_data
./build/platform/sim/hog_sim --bridge 8765 --data-dir hog_data
```

Then open the page link the second command prints, `tools/phone/index.html?bridge=ws://127.0.0.1:8765/?t=...`,
in Chrome on the same computer. The `t=` part is a random token made at each start: the bridge only answers a
page that has it, so another website open in the browser can't read your rides or change the simulator's
settings. Keep the link to yourself: the bridge also refuses pages from other sites, but a sandboxed frame on
any site can pass that check, so the token is what keeps them out. The page leaves it out of what it sends to
Strava when you connect. One page at a time: a second one is told the bridge is busy. The first command records the built-in test ride; the second shows
the device and serves the page. With your relay
set up, the ride goes to your real Strava account. Add `&fake_strava=1` to try it against a pretend Strava
instead. The `sim_bridge` test runs this whole path in CI.

## Pair your phone with the bike computer

Do this once for each phone or computer, before the page can reach the unit:

1. On the bike computer open **Settings**, then **Phone**, then **Pair a phone or computer**. It shows a
   6 digit code for 2 minutes.
2. On the phone page tap **Connect** and pick **ComputerHog** with four letters and digits after it.
3. Type the code. The unit says **Paired**, and from then on **Connect** goes straight through, even mid ride.

**Settings, Phone** lists the paired phones; tap one to forget it. The unit only shows up in a phone's
Bluetooth list while a phone is paired or the code is on screen. In the interactive simulator,
`hog_sim --bridge 8765` pairs the same way (its name is ComputerHog SIM); the headless bridge needs no pairing.

| The code | Paired | Settings, Phone |
|---|---|---|
| <img src="docs/screens/PAIRCODE-light.png" width="240" alt="Pair a phone, with the code 482 913"> | <img src="docs/screens/PAIRED-light.png" width="240" alt="Paired: iPhone can now send routes and get rides"> | <img src="docs/screens/PHONE-light.png" width="240" alt="The Phone page listing a connected iPhone"> |

## Send routes from your phone

The same page sends routes to the bike computer over Bluetooth. Open the page's **Routes** tab and
either:

- **Ride with GPS:** sign in once (through the same kind of free relay as Strava uploads,
  [docs/ridewithgps-setup.md](docs/ridewithgps-setup.md)), then search your routes or your pinned
  routes, or paste a route link someone shared. Routes come as TCX, so Ride with GPS's own cue sheet
  comes along.
- **File:** download the route from the Strava or RideWithGPS app to Files and choose it.

Check the preview and tap **Send to device**. The device saves it and asks whether to navigate it now. During a ride the
question keeps out of the way: a short **Start** or **Lap** closes it and pauses or laps as usual; tap
Navigate or hold **Start** to follow the route. To end the ride, close the question first,
then hold **Start**. It closes by itself after 10 seconds.

| Ride with GPS | A file |
|---|---|
| <img src="docs/phone-rwgps.png" width="300" alt="The Routes tab listing Ride with GPS routes"> | <img src="docs/phone-routes.png" width="300" alt="The Routes tab after sending a route file"> |

### Sync Ride with GPS on the unit

The bike computer can also fetch your **pinned** Ride with GPS routes by itself over Wi-Fi, with no phone
in between. Open **Routes** from the home screen: the top row, **Sync Ride with GPS**, syncs them, and it
syncs by itself each time Routes opens (turn that off on the Ride with GPS page). Routes that came down
say **New** until you open them. A route unpinned on Ride with GPS stays on the unit; one you delete on the
unit comes back only if it changes on Ride with GPS. Nothing syncs during a ride.

Hold the sync row (or hold **Start** on it) for the Ride with GPS page: sync now, the automatic sync, and
sign out. To sign in, either tap **Send sign-in** on the phone page's Routes tab while connected, or
choose **Sign in here** and type your relay address, email and password once. The password goes once
through your own relay to Ride with GPS; the unit keeps only the sign-in token, in `rwgps.json`. A saved
Wi-Fi network is needed (Settings, Wi-Fi). Setup: [docs/ridewithgps-setup.md](docs/ridewithgps-setup.md).

| Syncing | Ride with GPS | Syncing, dark | Ride with GPS, dark |
|---|---|---|---|
| <img src="docs/screens/SYNCING-light.png" width="180" alt="The sync row with a progress bar above the routes"> | <img src="docs/screens/RWGPS-light.png" width="180" alt="Sync now, Sync when Routes opens and Sign out"> | <img src="docs/screens/SYNCING-dark.png" width="180" alt="Syncing, dark theme"> | <img src="docs/screens/RWGPS-dark.png" width="180" alt="Ride with GPS page, dark theme"> |

### Which browser

- **iPhone:** use the free Bluefy browser from the App Store. Safari and Chrome on iPhone can't use
  Bluetooth from a web page.
- **Android or a computer:** use Chrome.
- **Where:** once GitHub Pages is turned on for this repository (Settings, Pages, Source: GitHub Actions),
  the page is at `https://jackson-smith0.github.io/ComputerHog/` and the page editor at `/editor/`. Until
  then, open `tools/phone/index.html` from a copy of the repository on a computer.

The phone talks to the device with a small protocol of its own, described in
[docs/phone-transfer-protocol.md](docs/phone-transfer-protocol.md). Routes never leave your phone and the
device, apart from Ride with GPS reads passing through your own relay. A native iPhone app with a Share button from the Strava and RideWithGPS apps is planned.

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
replaced by its default. Edit it by hand, or from the phone page's **Device** tab, which reads the
device's settings when it connects and sends them back with your changes over Bluetooth. Settings the
form doesn't show, such as the zones, are kept as they are. The device checks the file first, refuses one with errors and keeps its
current settings, and uses the new ones from its next start.

<img src="docs/phone-device.png" width="300" alt="The Device tab's settings form">

| Key | Default | Meaning |
|---|---|---|
| `version` | `1` | File format version |
| `units` | `"metric"` | `"metric"` or `"imperial"` |
| `theme` | `"light"` | `"light"` or `"dark"`; Settings on the device switches it and saves it |
| `brightness_pct` | `60` | Screen brightness, 10 to 100; Settings on the device steps it 20, 40, 60, 80, 100 and saves it |
| `utc_offset_min` | `0` | Local time offset from UTC in minutes, -720 to 840; used when `time_zone` is not set. A fixed offset never changes for summer time, so pick the zone under Settings, Date and time |
| `time_zone` | not set | Time zone such as `"America/New_York"`, with summer time; Settings on the device picks from 16 zones and saves it |
| `clock_24h` | `true` | `false` shows a 12-hour clock such as 7:15 PM |
| `time_auto` | `true` | Take the time from GPS; when the unit's clock is off by more than 30 s it learns the difference |
| `clock_adjust_s` | `0` | Seconds added to the unit's clock, set by hand or learned from GPS |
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
page is skipped and the reason is printed. If no usable page is left, the default pages are shown.
A page may also carry `zone_styles`, one per field (`auto`, `off`, `bar`, `number`, `fill`, or `gauge`
for heart rate); the unit writes them when you set zone colours there, and the page editor keeps them. A page the unit
skipped (an unknown field, say) is left out when you next save on the unit. A `pages.json` sent from
the phone is used at once.
**Send to device** in the editor sends the pages straight to the bike computer over Bluetooth (on iPhone,
in Bluefy); the phone page's Device tab can also send a saved `pages.json`.

## Build and test (host)

Requires CMake 3.24+, Ninja and a C++20 compiler. The simulator also needs SDL2 (`libsdl2-dev`).

```bash
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
```

## Firmware (Geoid CC700 Pro)

The device firmware is an ESP-IDF project in [`platform/cc700pro/`](platform/cc700pro/README.md). It runs
the same ride engine, pages and recorder as the simulator on board drivers taken from
[c606-oss](https://github.com/HighwayStar/c606-oss). It is not yet tested on a device (Phase 4).

```bash
tools/build_firmware.sh        # ESP-IDF 5.4.2 in Docker or Podman; image in platform/cc700pro/build/
```

Before anything is written to a new unit, run the read-only first-contact check. It confirms the chip has
8 MB PSRAM with secure boot and flash encryption off, then takes and verifies a full 16 MB backup:

```bash
pip install -r tools/device/requirements.txt
python3 tools/device/first_contact.py -p /dev/ttyACM0
```

### Battery life

The CPU runs at 240 MHz while it draws the screen or a street map, or installs an update, and at 80 MHz the
rest of the time. The unit keeps a power log in `computerhog/power/`: one file per start, a line a minute
with the battery voltage and percentage, whether a charger is in, and what the unit was doing. Copy the
folder off with **Settings**, **USB drive**, then:

```bash
python3 tools/power/battery_report.py path/to/power
```

It prints how fast the battery fell on each stretch away from the charger and how many hours a full
charge would last at that rate. An empty file named `fixed-240mhz` in `computerhog/power/` keeps the CPU
at 240 MHz from the next start, to compare. The test procedure is in
[the Phase 7 plan](docs/superpowers/plans/2026-12-17-phase-7-power.md).

## Simulator

`hog_sim` runs the real UI in a 240x320 window (shown at 2x) and replays a GPX ride through the ride
engine as if GPS and sensors were live. With no `--replay` it plays a built-in 30-minute test ride.

```bash
./build/platform/sim/hog_sim --replay my_ride.gpx --rate 10 --theme dark
```

To navigate while replaying, give it a route. The test route and a ride along it (with one wrong turn and
a stretch the wrong way) are in `tests/fixtures/`; sounds print as `[beep: turn ahead]` and so on:

```bash
./build/platform/sim/hog_sim --route tests/fixtures/nav_route.gpx --replay tests/fixtures/nav_ride.gpx --rate 10
```

Routes in the data folder's `routes/` appear in the route list (Routes on the home screen). To check navigation without a
window, `--nav-check` prints every announcement and alert and fails if a turn was missed:

```bash
./build/platform/sim/hog_sim --headless --nav-check --route tests/fixtures/nav_route.gpx --replay tests/fixtures/nav_ride.gpx
```

The simulator keeps its files in a data folder, `hog_data` unless `--data-dir` says otherwise:
`settings.json`, `pages.json` (from the page editor), `sensors.json`, routes in `routes/` and the recorded
rides in `rides/`. Three made-up sensors (a strap, a power meter and a speed/cadence sensor) are around to
pair under Settings, then Sensors; they connect but send no data, as the replay already feeds heart rate
and power.

To record the whole test ride without a window, with laps every 10 minutes:

```bash
./build/platform/sim/hog_sim --headless --record --data-dir out/data
```

Keys stand in for the three buttons:

| Key | Button | Short press | Long press (hold 1 s) |
|---|---|---|---|
| `1` | Power | Display sleep; any key or a tap wakes it | Turn off? (hold again to confirm) |
| `2` | Lap | Lap during a ride, previous page otherwise; next option in lists | Next page during a ride, home otherwise |
| `3` | Start | Start, pause or resume | End the ride: Save, Discard or Resume |

Swiping left or right with the mouse changes pages, a swipe down from the top opens the ride menu,
and clicking taps. The simulator starts on home.
`Esc` quits.

Headless mode writes PNG screenshots of every page in both themes at the given ride seconds
(`--flow` adds the lap, end of ride and summary screens, and with `--route` and `--nav-replay` the
navigation screens):

```bash
./build/platform/sim/hog_sim --headless --at 300,900,1230 --out out/screens
```

## License

Copyright (C) 2026 Jackson Smith. Licensed under GPL-3.0-or-later, see [LICENSE](LICENSE). The CC700 Pro board drivers in `platform/cc700pro/board/` and
`tools/device/flash_app.py` come from [c606-oss](https://github.com/HighwayStar/c606-oss) by the c606-oss
authors (GPL-3.0-or-later); [platform/cc700pro/board/README.md](platform/cc700pro/board/README.md) lists
each file and what changed. Third-party libraries keep their own licenses: LVGL (MIT), tinyxml2 (zlib),
cJSON (MIT), doctest (MIT), stb (public domain, simulator screenshots only), and the Barlow fonts in `ui/fonts/` (SIL Open Font License 1.1).
The Mapsforge map file reader in `core/map/mapsforge/` also comes from c606-oss (GPL-3.0-or-later; its
[README](core/map/mapsforge/README.md) lists what changed), and the upstream Mapsforge test maps in
`tests/fixtures/maps/` are LGPL-3.0. Street maps drawn on the unit are OpenStreetMap data (ODbL), credited
on screen as © OpenStreetMap.
