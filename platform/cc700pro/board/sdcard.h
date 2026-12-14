/* SPDX-License-Identifier: GPL-3.0-or-later
 * From c606-oss (https://github.com/HighwayStar/c606-oss), main/sdcard.h at commit
 * ec9f1ee6ef88bda847091ef94180399831e63f87. Unmodified.
 * See platform/cc700pro/board/README.md. */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#include "driver/sdmmc_host.h"

#define SD_MOUNT_POINT "/sdcard"

typedef struct {
    bool mounted;
    char name[8];
    uint32_t size_mb;
    bool high_speed;
    int root_entries;
} sdcard_info_t;

/* Host/slot settings shared with the USB MSC path. */
void sdcard_host_config(sdmmc_host_t *host, sdmmc_slot_config_t *slot);

esp_err_t sdcard_mount(void);
/* Unmount the FAT and release the SDMMC host. */
esp_err_t sdcard_unmount(void);
const sdcard_info_t *sdcard_info(void);
