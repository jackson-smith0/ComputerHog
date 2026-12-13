/* SPDX-License-Identifier: GPL-3.0-or-later
 * From c606-oss (https://github.com/HighwayStar/c606-oss), main/touch.h at commit
 * ec9f1ee6ef88bda847091ef94180399831e63f87. Unmodified.
 * See platform/cc700pro/board/README.md. */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

typedef enum { TOUCH_NONE = 0, TOUCH_FT6X36, TOUCH_CST328, TOUCH_AXS15231 } touch_chip_t;

esp_err_t touch_init(void);
touch_chip_t touch_chip(void);
const char *touch_chip_name(void);

/* Polls the controller. Returns true while a finger is down; x/y are raw
 * controller coordinates (0..LCD_H_RES-1 / 0..LCD_V_RES-1 expected). */
bool touch_read(uint16_t *x, uint16_t *y);
