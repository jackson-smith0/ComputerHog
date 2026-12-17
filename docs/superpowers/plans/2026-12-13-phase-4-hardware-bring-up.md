# Phase 4: Hardware Bring-up Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** ComputerHog runs on a real Geoid CC700 Pro: the screens, keys, touch, backlight, GNSS, helper chip (battery, barometer, clock, power) and eMMC all work, the stock firmware can always be put back, and a first GPS-only ride gives a FIT file that Strava accepts.

**Architecture:** An ESP-IDF 5.4.2 project in `platform/cc700pro/`. The low-level board drivers come from c606-oss (GPL-3.0-or-later, `platform/cc700pro/board/`); everything above them is ComputerHog's own `core/` and `ui/`, built unchanged as one component. `main/main.cpp` joins the two: helper chip frames and NMEA state go through `device_inputs` (host tested) into `RideEngine` and `App`, and files go through `FatStorage` (host tested) into `/sdcard/computerhog/` on the eMMC. The image goes into the vendor's `ota_0` slot only; the vendor bootloader, partition table, NVS and helper chip firmware are never touched.

**Tech Stack:** ESP-IDF 5.4.2 (Docker image `espressif/idf:v5.4.2`), C++20, LVGL 9.6 fetched at the pinned commit, esptool 5.7, Python 3 for the device scripts, doctest and unittest on the host.

**Spec:** `docs/superpowers/specs/2026-12-11-computerhog-design.md` (Phase 4, first-contact checklist, Reuse, Risks).

## Global Constraints

- Never `idf.py flash` and never write outside `ota_0` and `otadata`. Every device step must be undoable with `tools/device/flash_app.py --restore`.
  (Since Dec 15, the firmware itself may also write `ota_1`, the empty slot, for updates over Wi-Fi: see `tools/ota/README.md`. `--restore` still brings the stock firmware back, since it rewrites `ota_0` and `otadata`.)
- Nothing is written to a unit before `tools/device/first_contact.py` has passed on it and its backup folder is stored in two places.
- Stay on ESP-IDF 5.4.2 (what c606-oss boots on this vendor bootloader) until a device test proves a newer one.
- Files from c606-oss keep their header naming the source commit and what changed; `platform/cc700pro/board/README.md` stays in step.
- Builds with `-Werror -fno-exceptions -fno-rtti` on host and device. Logic that can live outside ESP-IDF code does, and gets host tests first.
- Anything that needs the device is a numbered step for Jackson, with what to send back (log, photo, file). The agent does not guess hardware facts it cannot see.
- No em dashes in user-facing text or docs. CLAUDE.md screenshot and catalogue rules apply to any UI change.

## Review Focus

1. Nothing in the scripts or firmware can write outside `ota_0`/`otadata`, and `first_contact.py` is read only (test `assert_never_wrote`).
2. The power handshake: the firmware must send `SendPowerOnCmd` until the helper chip answers, or the chip cuts power. Holding Power must never switch off during a ride.
3. `FatStorage::write_atomic` on FAT, which cannot rename over a file: a power cut at any point leaves either the old or the new contents (host tests `device FAT backend*`).
4. The c606-oss attribution: every copied file has its header, the LICENSE is the GPL-3.0 text, and the README credits c606-oss.

---

### Task 0: License, scaffold, CI and first contact (done in the PR that adds this plan)

- [x] LICENSE is GPL-3.0; README has a License section crediting c606-oss.
- [x] `platform/cc700pro/` builds with ESP-IDF 5.4.2 (`tools/build_firmware.sh`); CI job `firmware` builds it and uploads `computerhog.bin`.
- [x] `device_inputs` (helper chip frames, keys, NMEA to `GnssFix`, wall clock) and `FatStorage`, with host tests.
- [x] `tools/device/first_contact.py` with tests against a fake esptool (`first_contact_script` in ctest); `tools/device/flash_app.py` from c606-oss `flash_poc.py`.

### Steps for Jackson: first contact (no flashing yet)

These need only the unit, a USB-C data cable and a computer. Nothing is written to the device.

- [x] **D1.** Unbox and charge. Do not install the Geoid app, pair the unit or accept any firmware update: a newer vendor build could lock the chip or change the partition layout.
- [x] **D2.** On the computer: `git pull`, then `pip install -r tools/device/requirements.txt` (Python 3.10 or newer).
- [x] **D3.** Switch the unit on and plug it in. Find its port: Linux `/dev/ttyACM0`, macOS `ls /dev/cu.usbmodem*`, Windows Device Manager (COM port). Close anything else that has the port open.
- [x] **D4.** Run `python3 tools/device/first_contact.py -p <port>`. It takes a few minutes. If esptool cannot connect: another cable or port, or hold all three buttons for a few seconds and run it again at once.
- [x] **D5.** If it ends with `STOP: this unit is locked, return it`, stop here and return the unit. If it stops for another reason, send `report.txt` from the new `backups/` folder.
- [x] **D6.** When it ends with `Done: every check passed`, copy the whole `backups/<date>-<MAC>/` folder to two places (for example a cloud drive and a USB stick), and send `report.txt` in the thread. The unit restarts into the stock firmware.

Result (2026-12-15, Jackson): ESP32-S3 rev v0.2, 8 MB PSRAM, 16 MB flash, secure boot and flash encryption off, all 16 MB backed up and verified per partition, vendor firmware boots from `ota_0`, `ota_1` empty. On macOS the port (`/dev/cu.usbmodem1101`) only appears once the unit is on and macOS has allowed the accessory; Homebrew Python needs a virtual environment (`python3 -m venv .venv`).

### Task 1: First boot

**Files:** none unless something fails.

- [x] **D7 (Jackson).** Partition table: `first_contact.py` already listed it (`ota_0` at `0x20000`, size `0x7d0000`). D8 starts with `flash_app.py --dry-run` as a final check.
- [x] **D8 (Jackson).** Get `computerhog.bin` from the latest green CI run (artifact `computerhog-cc700pro`) or `tools/build_firmware.sh`, then `python3 tools/device/flash_app.py -p <port> --app computerhog.bin`.
- [x] **D9 (Jackson).** Record the boot log: `python3 tools/device/boot_log.py -p <port>` restarts the unit and saves `boot-<date>.log`, reopening the USB port when it comes back after the restart (a terminal opened by hand misses the app's first log lines). ROM and early bootloader lines are not kept; the Step 1 checks are app lines. If the log shows `waiting for download`, switch the unit off and on, then run it again with `--no-reset`. Send the log file and a photo of the screen.
- [ ] **D10 (Jackson).** Restore drill, before going further: `python3 tools/device/flash_app.py -p <port> --restore backups/<folder>` (writes back the saved `ota_0` and `otadata`); confirm the stock firmware starts with its settings; then flash ComputerHog again (D8).
- [x] **Step 1:** From the log, check: PSRAM about 8 MB free, `ST7789 240x320 on i80x8`, touch `CST328 at 0x5A`, the helper chip answers the power-on command (no shutdown after a few seconds), eMMC mounted, `NMEA detected at 115200 baud`. Each one that fails becomes its own fix with a host test where possible.
  Result (2026-12-15, boot log from `boot_log.py`): every check passed. 8189 KB PSRAM free, `ST7789 240x320 on i80x8 @ 15 MHz`, `CST328 at 0x5A`, the helper chip answered the power-on command, the eMMC mounted (3650 MB, the vendor folders untouched), `NMEA detected at 115200 baud`. The RIDE page showed correctly (orientation and colours right, battery 71%). The CPU runs at 160 MHz (the IDF default); 240 MHz is a Phase 7 power question. The status bar clock read `--:--` indoors: the RTC never reached the display (fixed in PR 12, which also logs the first RTC frame).
- [ ] **Step 2:** If the unit boot-loops or stays dark: restore (D10) and compare against c606-oss's `cc700pro` build on the same unit to separate a driver problem from a glue problem.

### Task 2: Display

**Files:** `platform/cc700pro/board/board_cc700pro.h` (only if needed), `platform/cc700pro/board/README.md`

- [ ] **D11 (Jackson).** Photos of the RIDE page in the light and dark themes (long press Lap switches), next to `docs/screens/RIDE-light-900s.png` on a phone.
- [ ] **Step 1:** Colours swapped red/blue: set `LCD_MADCTL 0x08`; garbled colours: `LCD_SWAP_COLOR_BYTES`. Record any change in the board README's table.
- [ ] **Step 2:** Judge the light theme in daylight (a design risk): if contrast is short, open a UI task with photos rather than tuning the panel.

### Task 3: Keys and touch

**Files:** `platform/cc700pro/main/device_inputs.cpp`, `tests/test_cc700pro_inputs.cpp`, `README.md` (key table)

- [x] **D12 (Jackson).** Press each key once, short and long, and send the log lines `key ...` with which physical key it was (top, left, right).
- [x] **Step 1:** If the roles differ from 0 Power, 1 Lap, 2 Start, change `key_for`, its test first.
  Result (2026-12-15): all six actions match (short and long on Power, Lap and Start); no change.
- [ ] **Step 2:** The helper chip reports a long press after about 0.5 s, the simulator after 1 s. Decide whether the device should wait for 1 s (count the repeats) so both feel the same; test in `device_inputs`.
- [ ] **Step 3:** Touch: swipe left and right changes page. First try: swipes did nothing although the CST328 was found. LVGL sent the gesture to the screen (child objects bubble gestures by default), not to the page; fixed in PR 12 with a UI test. Check again on the device, including direction. If axes are mirrored, set `TOUCH_MIRROR_X/Y` or `TOUCH_SWAP_XY`.

### Task 4: GNSS

**Files:** `platform/cc700pro/board/board_cc700pro.h`, `platform/cc700pro/main/main.cpp`

- [x] **Step 1:** c606-oss found this unit's GNSS at 115200 baud, not the 921600 that `board_c606pro.h` opens first. Define `GPS_UART_BAUD 115200` for the CC700 Pro (a change to note in the board README) so the probe does not cost 2 s per boot.
- [ ] **D13 (Jackson).** Outdoors, unit on, still: note the time to the first fix (GPS icon) and send the log.
- [ ] **Step 2:** Check `RideEngine` gets one fix per second with speed and altitude, and that the clock switches from the helper chip RTC to GPS time (c606-oss saw the RTC 79 min off on a never-activated unit).

### Task 5: Helper chip: battery, barometer, clock, power

**Files:** `platform/cc700pro/main/main.cpp`, `platform/cc700pro/main/device_inputs.*`, tests

- [ ] **Step 1:** Battery percent on the status bar matches the stock firmware's (D14: Jackson compares).
- [ ] **Step 2:** The barometer and temperature stream only starts after a long press of the Power key following an ESP32-only reset (c606-oss). On our UI a long Power opens the route list. Decide the rider-facing answer (for example a "hold Power to start the barometer" hint until the first sample, or living with GPS altitude until then) and test it.
- [ ] **Step 3:** Power off: hold Power 4.5 s before a ride or on the summary switches off; during a ride or at the Save/Discard prompt it does nothing. Decide whether the long press should still open the route list on its way there. D15: Jackson confirms the unit stays off and starts again with the Power key.
- [ ] **Step 4:** Charger: a power-on reason of 5 or 6 means the charger woke the unit. Decide whether to show a charging screen or switch off again; D16: Jackson plugs in a switched-off unit and reports what happens.
- [ ] **Step 5:** Buzzer: opencc600 found it on the CC600: helper chip control frame `E2 01 XX` plays built-in sound XX (0x00 to 0x1B, its `docs/REVERSE_NOTES.md`). `HOG_TEST_SOUNDS=1 tools/build_firmware.sh -B build-sounds build` builds firmware that plays each one at start with its number in the log (`platform/cc700pro/main/buzzer_sounds.hpp`). D19: Jackson listens and notes which sounds his unit plays; until then `LogBuzzer` logs beeps.

### Task 6: eMMC and recording

**Files:** `platform/cc700pro/main/fat_storage.*`, tests

- [ ] **Step 1:** Rides, settings and pages land in `/sdcard/computerhog/`; nothing else on the eMMC changes.
- [ ] **Step 2:** Crash safety on the device: D17, Jackson starts a ride, waits a few minutes, holds all three buttons (hard reset) and checks the unfinished ride is recovered on boot.
- [ ] **Step 3:** Getting files off before Bluetooth (Phase 5): port c606-oss `usb_msc.c` as a minimal USB drive mode (the spec has USB drive mode under Later; this pulls only the read path forward for testing), or a serial dump. Pick one with Jackson.

### Task 7: First GPS-only ride

- [ ] **D18 (Jackson).** Ride with the unit and a phone recording Strava. Send the FIT file.
- [ ] **Step 1:** Decode it with `tests/fit_check.py`; compare distance, elevation and moving time with the phone (within a few percent); upload to Strava.
- [ ] **Step 2:** Update `docs/superpowers/specs/2026-12-11-computerhog-design.md` and the README with what was verified on the device.

### Later phases that build on this

- Phase 5: NimBLE central for sensors, and the phone transfer service on the radio (already host tested).
- Phase 7: sleep, backlight timeout, battery estimate, watchdog, long soak runs.
