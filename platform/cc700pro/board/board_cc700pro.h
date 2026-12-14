/* SPDX-License-Identifier: GPL-3.0-or-later
 * From c606-oss (https://github.com/HighwayStar/c606-oss), main/board_cc700pro.h at commit
 * ec9f1ee6ef88bda847091ef94180399831e63f87. Modified for ComputerHog on 2026-12-14: the GNSS is
 * opened at 115200 baud first.
 * See platform/cc700pro/board/README.md. */
/*
 * Geoid CC700 Pro board definition: the C606 Pro's pins, 8-bit panel bus,
 * octal PSRAM and keys (board_c606pro.h), with the plain C606's ST7789 init
 * and GPIO43/44 driven high.
 *
 * From its vendor firmware CC700Pro_V1.712 (Apr 2 2026) and the running
 * device: the pin map read live from the GPIO matrix / IO_MUX over JTAG
 * matches board_c606pro.h + board.h; mg_panel_st7789_init() @ 0x420322b8
 * sends the C606 sequence byte for byte (constants at 0x3c373718, the C606
 * Pro's gamma tables are not in the image). See docs/HARDWARE.md, "Geoid CC700 Pro".
 */
#pragma once

#define BOARD_NAME           "CC700 Pro"
#define LCD_ST7789_INIT_PRO  0    /* the C606's init table */
#include "board_c606pro.h"

/* c606-oss docs/HARDWARE.md: on the CC700 Pro the GNSS answered at 115200, not the
 * 921600 the C606 Pro opens it at. Start there so the baud probe (gps.c) does not
 * spend 2 s on 921600 every boot; it still tries the other rates. */
#undef GPS_UART_BAUD
#define GPS_UART_BAUD        115200

/* The vendor firmware leaves GPIO43/44 (default UART0 pins) as plain
 * outputs driven high; mirror that before LCD init. The C606 / C706 vendor
 * builds do the same only on an NVS HW-variant flag. */
#define LCD_AUX_HIGH_MASK    ((1ULL << 43) | (1ULL << 44))
