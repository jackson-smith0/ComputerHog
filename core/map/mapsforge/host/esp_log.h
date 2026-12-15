/* SPDX-License-Identifier: GPL-3.0-or-later
 * Host stand-in for ESP-IDF's esp_log.h, enough for mapfile.c: warnings and errors go to
 * stderr, info and debug lines are dropped. */
#pragma once
#include <stdio.h>
#define ESP_LOGE(tag, fmt, ...) fprintf(stderr, "E %s: " fmt "\n", tag, ##__VA_ARGS__)
#define ESP_LOGW(tag, fmt, ...) fprintf(stderr, "W %s: " fmt "\n", tag, ##__VA_ARGS__)
#define ESP_LOGI(tag, fmt, ...) ((void)(tag))
#define ESP_LOGD(tag, fmt, ...) ((void)(tag))
