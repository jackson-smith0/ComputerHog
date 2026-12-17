# CC700 Pro board drivers (from c606-oss)

The C files in this folder come from [c606-oss](https://github.com/HighwayStar/c606-oss) by the
c606-oss authors, licensed GPL-3.0-or-later, taken from `main/` at commit
`ec9f1ee6ef88bda847091ef94180399831e63f87` (Nov 1, 2026). Its `cc700pro` build was run on a real
Geoid CC700 Pro by its authors (display, touch, keys, helper chip link, eMMC, GPS). Their
reverse-engineering notes are in c606-oss `docs/HARDWARE.md`.

Each file starts with a header naming its source file and whether it was changed.

| File | What it does | Changed |
|---|---|---|
| `board.h`, `board_c606pro.h`, `board_cc700pro.h` | Pin map, panel bus, helper chip frame constants, key roles | `board.h`: only the CC700 Pro is selected; `board_cc700pro.h`: GNSS opened at 115200 baud first |
| `lcd.c/.h` | ST7789 240x320 on the 8-bit i80 bus, vendor init sequence | no |
| `backlight.c/.h` | Backlight PWM on GPIO45 | no |
| `touch.c/.h` | FT6336 / CST328 / AXS15231 touch over I2C | no |
| `nrf_link.c/.h` | UART link to the nRF helper chip: frames, CRC, keys, power, GPS power | no |
| `gps.c/.h`, `gps_aid_protocol.c/.h`, `epo.c/.h` | Airoha GNSS on UART0: baud probe, NMEA parser, time and EPO assistance | no |
| `sdcard.c/.h` | eMMC on SDMMC slot 1, FAT mount at `/sdcard` | no |
| `usb_msc.c/.h` | USB drive mode: the eMMC as a USB disk through TinyUSB (esp_tinyusb 1.7.6), and the USB port given back to the serial console | the caller closes its files first (c606-oss's track log, map view and debug log calls removed); USB strings say ComputerHog |
| `ui_port.c/.h` | LVGL 9 display and touch glue, render task, UI lock | developer console mirror and Cyrillic fonts removed; render hooks around `lv_timer_handler()` (`ui_port_set_render_hooks`, used to hold the CPU clock up while drawing) |

Everything above this layer (ride engine, pages, navigation, recording, phone sync) is ComputerHog's
own code in `core/` and `ui/`, joined to these drivers by `platform/cc700pro/main/`.

To take a newer c606-oss version: copy the files again, redo the changes listed above, update
the commit in this file and in each header, and build.
