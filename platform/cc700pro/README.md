# ComputerHog firmware for the Geoid CC700 Pro

An ESP-IDF 5.4 project that runs ComputerHog's ride engine, recorder and screens (`core/`, `ui/`) on
the CC700 Pro. Status: builds in CI, not yet run on a device. The bring-up steps are in
[the Phase 4 plan](../../docs/superpowers/plans/2026-12-13-phase-4-hardware-bring-up.md).

| Folder | What is in it |
|---|---|
| `board/` | Board drivers from [c606-oss](https://github.com/HighwayStar/c606-oss) (GPL-3.0-or-later): display, backlight, touch, helper chip link, GNSS, eMMC, LVGL glue. See [board/README.md](board/README.md). |
| `main/` | `app_main`: starts the drivers and feeds keys, GPS, barometer, battery and clock into the app. `device_inputs` and `fat_storage` have no ESP-IDF code and are unit tested on the host. `wifi_esp` (the radio), `https_fetch` (resumable HTTPS downloads to a slot or a file) and `ota_updater` (updates over Wi-Fi and the rollback guard) are the Wi-Fi side. |
| `components/hog/` | Builds `core/`, `hal/` and `ui/` from the repo as one component, with the host build's warning flags. |
| `components/tinyxml2/`, LVGL | Fetched at configure time at the commits pinned in `cmake/deps.cmake`, so the device draws with the same LVGL 9.6 as the simulator. |
| `lv_conf/` | `ui/lv_conf.h` plus the two settings that differ on the device (C malloc into PSRAM, no SDL). |

## Build

```bash
tools/build_firmware.sh            # from the repo root, needs Docker or Podman
```

or with ESP-IDF 5.4 installed: `cd platform/cc700pro && idf.py build`. The image is
`platform/cc700pro/build/computerhog.bin`. CI builds it on every push (job `firmware`) and keeps it as
the `computerhog-cc700pro` artifact.

ESP-IDF 5.4.2 is the version c606-oss runs on this device with the vendor bootloader; move to a newer
one only after a device test.

## Install, the safe way

**Never run `idf.py flash`.** It would replace the vendor bootloader and partition table. ComputerHog,
like c606-oss, goes into the vendor's own `ota_0` app slot and leaves everything else alone, so the
stock firmware can always be put back.

1. Once per unit, before anything else: `python3 tools/device/first_contact.py -p PORT`. Read only.
   It checks for 8 MB PSRAM, secure boot off and flash encryption off, then takes and verifies a full
   16 MB backup into `backups/`. If it reports the unit is locked, return it.
2. `python3 tools/device/flash_app.py -p PORT --dry-run` prints the partition table it found.
3. `python3 tools/device/flash_app.py -p PORT` backs up `ota_0` and `otadata` again, writes
   `computerhog.bin` to `ota_0`, erases `otadata` and resets.
4. Logs: `idf.py -p PORT monitor` (or any serial terminal at the USB-C port).

Back to stock: `python3 tools/device/flash_app.py -p PORT --restore backups/<folder>` (writes the saved `ota_0` and `otadata` back).

Once ComputerHog is on the unit, later versions can also go on over Wi-Fi, into the other app slot
(`ota_1`, or `ota_0` when running from `ota_1`): see [tools/ota/README.md](../../tools/ota/README.md).
`flash_app.py` still writes `ota_0` and erases `otadata`, so a USB install always starts from `ota_0`
whichever slot was running. Wi-Fi keeps nothing in the vendor's NVS.

If the device hangs, hold all three buttons for a few seconds: the helper chip power-cycles the ESP32.

## Keys

The helper chip reports key 0, 1 and 2. They map to Power, Lap and Start as in the simulator (the
c606-oss key roles for this board; confirming them is a Phase 4 step). Holding Power for about 4.5 s
switches the device off before a ride or on the summary after one, never while a ride is running or
waiting for Save or Discard. The long press opens the route list first, as in the simulator.
