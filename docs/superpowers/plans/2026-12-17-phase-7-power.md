# Phase 7: battery life, soak and polish

Goal: know how long a charge lasts on ComputerHog, make it last longer, and show the unit stays up
through long rides. Stock firmware claims 12 to 25 hours. Nobody has measured ours yet, and the
battery's capacity is unknown.

The rule for this phase: measure, change one thing, measure again on the same unit.

## Where the power goes (expected, not measured)

- Backlight: likely the largest single draw while the screen is on. Display sleep (a short Power
  press) already turns it and the panel off.
- ESP32-S3: since the street maps landed (PR 21) the CPU runs at 240 MHz all the time, even when
  idle. Clock scaling lets it drop to 80 MHz between bursts of work.
- GNSS receiver: on whenever the unit is on.
- Radios: Bluetooth while sensors are paired, Wi-Fi only while the Wi-Fi or Updates page has it on.

## Step 1: measure (this PR)

- `core/power/power_log.hpp`: `computerhog/power/power-NNNN.csv` on the eMMC, one file per start,
  a line a minute (and one at once when the charger goes in or out). Each line has the battery
  voltage and percentage from the helper chip, the charger status byte, the ride state, whether
  the screen is on and its brightness, the CPU clock range, GPS fix and satellites, Wi-Fi,
  connected sensors, street map drawing time in that minute, and free memory. Synced each time,
  so a flat battery loses at most one line. The newest 40 files are kept.
- `tools/power/battery_report.py`: reads those files and prints, for every stretch on battery,
  how fast the percentage and voltage fell and how many hours a full charge would last at that
  rate, next to what the unit was doing.

## Step 2: CPU clock scaling (this PR)

- `CONFIG_PM_ENABLE`, set up by `platform/cc700pro/main/power.cpp`: 240 MHz when busy, 80 MHz
  when idle. 80 is the lowest step that keeps the APB bus at 80 MHz, so the GNSS and helper chip
  UARTs, the LCD bus, I2C and the backlight PWM run unchanged. No light sleep (NMEA would be lost).
- Held at 240 MHz while: LVGL runs (`ui_port_set_render_hooks`), a street map draws (map task
  and the boot benchmark), an update is checked, downloaded or received, and in USB drive mode.
  The ESP-IDF drivers hold their own locks (UART, LCD, SD/MMC, Wi-Fi, Bluetooth).
- A file named `fixed-240mhz` in `computerhog/power/` turns scaling off at the next start, so the
  same firmware can be measured both ways. The power log records which mode was on.

## Battery test (on the unit)

Two runs, the same conditions each time: A with `fixed-240mhz` (as v0.4.0 behaves), B without.

1. Charge the unit to 100%.
2. For run A: Settings > USB drive, make a folder `power` inside `computerhog` if there is none,
   put an empty file named `fixed-240mhz` in it, eject, Done. For run B: delete that file the same
   way.
3. Unplug the cable. Put the unit by a window (or outside) where it gets a GPS fix.
4. Start a ride on the RIDE screen and leave it with the screen on, at the brightness you ride
   with. Do not touch it for 3 hours (or until it switches itself off, to learn the full run time).
5. Plug in, Settings > USB drive, copy the `computerhog/power` folder to the Mac, eject, Done.
6. `python3 tools/power/battery_report.py ~/Desktop/power` (or send the CSV files over).

## Later steps (each measured with the same test)

- Screen: a timeout that dims or sleeps the backlight while riding without stops or touches,
  woken by a key, a turn cue or an alert. UI change: mockups first.
- GNSS: what the receiver's own low-power modes cost in accuracy.
- Light sleep while the screen is off and no ride is running.
- Watchdog: a hung main loop restarts the unit (an open ride is recovered on start) instead of
  freezing.
- Battery estimate on screen (hours left) once the rates are known. UI change: mockups first.
- Soak: an 8 hour ride with sensors and the map page, then the power log and boot log checked for
  restarts and falling free memory.
- Open device checks carried over: charge status byte values (on battery, plugged, full), indoor
  GPS drift, whether a long Power hold cuts power if the app hangs, backup restore drill, map
  redraw time riding with no route.
