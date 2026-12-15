/* SPDX-License-Identifier: GPL-3.0-or-later
 * From c606-oss (https://github.com/HighwayStar/c606-oss), main/usb_msc.h at commit
 * ec9f1ee6ef88bda847091ef94180399831e63f87. Changed: the caller closes its files before
 * usb_msc_enter() (c606-oss stopped its own track log and map view there).
 * See platform/cc700pro/board/README.md. */
#pragma once
#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Expose the eMMC to the USB host as a mass-storage device.
 * One-way: the USB PHY is taken from USB-Serial-JTAG (console/flashing die
 * until reboot). Close every file on /sdcard first; this unmounts it. */
esp_err_t usb_msc_enter(void);
bool usb_msc_active(void);

/* Restore the USB PHY to USB-Serial-JTAG. Called at boot (safety net after a
 * crash in MSC mode) and before leaving MSC mode. */
void usb_phy_route_to_serial_jtag(void);

/* Uninstall TinyUSB, restore the PHY and reboot. */
void usb_msc_leave_and_restart(void);

#ifdef __cplusplus
}
#endif
