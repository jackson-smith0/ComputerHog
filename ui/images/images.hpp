#pragma once

#include <lvgl.h>

extern "C" {
// Sir Loin's head (CrankHog's mascot) in his orange cap, 40 x 40, from tools/logo.
extern const lv_image_dsc_t sir_loin_badge_40;
// A bicycle in white, 28 x 28, to tint with image recolour.
extern const lv_image_dsc_t bike_icon_28;
// Sensor kinds for the Sensors page, white, 28 x 28, to tint with image recolour: a heart,
// a lightning bolt (power) and a chainring with its crank (speed and cadence).
extern const lv_image_dsc_t heart_icon_28;
extern const lv_image_dsc_t power_icon_28;
extern const lv_image_dsc_t speed_cadence_icon_28;
// The heart at the sizes the heart rate gauge uses in small and big fields.
extern const lv_image_dsc_t heart_icon_20;
extern const lv_image_dsc_t heart_icon_44;
// Metric groups of the field picker, white, 16 x 16, to tint with image recolour.
extern const lv_image_dsc_t speed_icon_16;
extern const lv_image_dsc_t clock_icon_16;
extern const lv_image_dsc_t hill_icon_16;
extern const lv_image_dsc_t heart_icon_16;
extern const lv_image_dsc_t power_icon_16;
extern const lv_image_dsc_t speed_cadence_icon_16;
extern const lv_image_dsc_t lap_icon_16;
extern const lv_image_dsc_t route_icon_16;
extern const lv_image_dsc_t device_icon_16;
// The startup screen's waving Sir Loin, 240 px wide with a transparent background, from
// tools/splash: splash_frame_count frames of splash_frame_ms each (RLE compressed I8).
extern const lv_image_dsc_t* const splash_frames[];
extern const uint32_t splash_frame_count;
extern const uint32_t splash_frame_ms;
}
