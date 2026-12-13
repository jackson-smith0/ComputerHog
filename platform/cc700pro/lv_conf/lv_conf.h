// LVGL configuration for the CC700 Pro firmware: the simulator's ui/lv_conf.h with the few
// settings that differ on the device. Found by LVGL through -I (see ../CMakeLists.txt).
#ifndef HOG_FW_LV_CONF_H
#define HOG_FW_LV_CONF_H

// Objects go through malloc, so anything over 4 KB lands in PSRAM (CONFIG_SPIRAM_USE_MALLOC);
// a 256 KB builtin pool would not fit in internal RAM.
#define LV_USE_STDLIB_MALLOC LV_STDLIB_CLIB
#define LV_USE_SDL 0

#include "../../../ui/lv_conf.h"

#endif  // HOG_FW_LV_CONF_H
