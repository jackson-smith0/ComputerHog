// LVGL 9 configuration for ComputerHog. Options not set here take LVGL's defaults.
#ifndef LV_CONF_H
#define LV_CONF_H

#define LV_COLOR_FORMAT_DEFAULT LV_COLOR_FORMAT_RGB565

// The firmware sets its own allocator first (platform/cc700pro/lv_conf/lv_conf.h).
#ifndef LV_USE_STDLIB_MALLOC
#define LV_USE_STDLIB_MALLOC LV_STDLIB_BUILTIN
// 512 KB: decoding a startup screen frame takes about 175 KB at once.
#define LV_MEM_SIZE (512 * 1024U)
#endif

#define LV_DEF_REFR_PERIOD 33
#define LV_DPI_DEF 143

#define LV_USE_LOG 1
#define LV_LOG_LEVEL LV_LOG_LEVEL_WARN
#define LV_LOG_PRINTF 1

#define LV_USE_SNAPSHOT 1

// The startup screen's frames are RLE compressed (ui/images/splash_frames.c).
#define LV_USE_RLE 1
#define LV_BIN_DECODER_RAM_LOAD 1  // LVGL decodes compressed images only with this

// Montserrat only for LVGL's built-in symbol glyphs (status icons). Text uses Barlow.
#define LV_FONT_MONTSERRAT_14 1
#define LV_FONT_DEFAULT &lv_font_montserrat_14

#ifndef LV_USE_SDL
#define LV_USE_SDL 1
#endif

#define LV_BUILD_EXAMPLES 0
#define LV_BUILD_DEMOS 0

#endif  // LV_CONF_H
