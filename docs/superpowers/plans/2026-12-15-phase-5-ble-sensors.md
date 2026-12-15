# Phase 5: Bluetooth Sensors on the Device

**Goal:** heart rate straps, power meters and speed/cadence sensors pair from the device (Settings, then Sensors, or the ride menu), are remembered, connect by themselves at start and after a dropout, and feed the ride pages and the saved FIT file.

**Architecture:** the logic is portable and host tested; only the radio is ESP-IDF code.

- `hal/ble_central.hpp`: the central role reduced to what sensors need (scan, connect, disconnect, and events taken with `poll()`). After a connection the platform finds the measurement and battery characteristics, turns notifications on, reads the battery once and reports `kReady`.
- `core/sensors/sensor_manager.*`: pairing, `sensors.json`, reconnecting and feeding `RideEngine` through the existing parsers (`ble_parsers`). While a paired sensor is missing the radio scans passively and connects as soon as it hears it, one attempt at a time (15 s limit, 3 s before the same sensor is tried again). Searching for new sensors uses an active scan, for the names in scan responses. One heart rate strap and one power meter at a time (pairing another replaces it); speed/cadence may be two sensors; up to 6 in all. A device offering power and speed/cadence is paired as power.
- `hal/fake_ble_central.*`: three made-up sensors for the simulator, screenshots and tests.
- `platform/cc700pro/main/ble_nimble.*`: NimBLE central. Commands from the main loop are run on the NimBLE host task; its events come back through a locked queue. Adverts are reported at most once a second per address. No bonding and nothing in the vendor NVS.
- `ui/app.*`: the Sensors list (state and battery per sensor, Add sensor, Close), the search list (redrawn as sensors are heard, the highlight stays on the same sensor) and Forget sensor? (Keep highlighted). Mid-ride these screens are for touch: short Start and Lap close them and pause or lap as usual, and they close by themselves after 30 s.

**Not in this phase:** the phone link over Bluetooth (the GATT server for routes and sync, Phase 6 on the device), ANT+ (the ANT+ radio is in the closed helper chip), sensor calibration (power meter zero offset), wheel size detection.

## Review Focus

1. NimBLE is only called from its host task; the main loop and taps only queue commands.
2. A sensor that is away never blocks the others (no connection attempt without hearing it first).
3. Wi-Fi coexistence: both radios share the antenna; ESP-IDF's software coexistence is on (`CONFIG_ESP_COEX_SW_COEXIST_ENABLE`).
4. Internal RAM: the boot log prints the free internal heap after Bluetooth starts.

## Steps for Jackson (on the unit)

1. Install the firmware attached to the PR with `tools/device/flash_app.py`, as before.
2. Capture the boot log (`tools/device/boot_log.py`) and send the lines starting `hog:` and `ble:` (the free heap after Bluetooth, "radio ready").
3. Settings, Sensors, Add sensor. Wear the strap (or spin the crank) and check it shows up with its name. Tap it: it should read "connecting", then "connected" with a battery level.
4. Start a ride: heart rate, power and cadence fields fill in, and the Bluetooth icon in the status bar lights up.
5. Walk away with the strap (or take it off and put it in another room) for a minute, then come back: it should reconnect by itself within a few seconds.
6. Turn the unit off and on: the sensor connects without pairing again.
7. Save a short ride and check the FIT file in Strava shows heart rate and power.
