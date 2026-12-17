/* SPDX-License-Identifier: GPL-3.0-or-later
 * From c606-oss (https://github.com/HighwayStar/c606-oss), main/ui_port.h at commit
 * ec9f1ee6ef88bda847091ef94180399831e63f87. Modified for ComputerHog on 2026-12-17: render hooks
 * (ui_port_set_render_hooks).
 * See platform/cc700pro/board/README.md. */
#pragma once
#include "esp_err.h"

esp_err_t ui_port_init(void);

/* Hold this around any lv_* call made outside the LVGL task. Recursive. */
void ui_lock(void);
void ui_unlock(void);

/* Last raw touch point (screen coordinates) and whether a finger is down. */
#include <stdint.h>
#include <stdbool.h>
bool ui_port_touch_state(int16_t *x, int16_t *y);
/* Simulate a finger at (x, y) for hold_ms (developer console). */
void ui_port_inject_touch(int16_t x, int16_t y, uint32_t hold_ms);
void ui_port_inject_swipe(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint32_t ms);

/* Called by the LVGL task just before and just after each lv_timer_handler() run, which is
 * where the screen is drawn (ComputerHog holds the CPU at full speed in between). Set before
 * ui_port_init or with the UI lock held; NULL for none. */
void ui_port_set_render_hooks(void (*begin)(void), void (*end)(void));
