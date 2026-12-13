/* SPDX-License-Identifier: GPL-3.0-or-later
 * From c606-oss (https://github.com/HighwayStar/c606-oss), main/gps_aid_protocol.h at commit
 * ec9f1ee6ef88bda847091ef94180399831e63f87. Unmodified.
 * See platform/cc700pro/board/README.md. */
#pragma once
#include <stddef.h>
#include <stdint.h>

/* Returns complete NMEA frame length, or 0 for invalid time / small buffer. */
size_t gps_aid_time_frame(uint32_t utc, char *out, size_t capacity);
