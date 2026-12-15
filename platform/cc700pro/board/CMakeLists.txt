# Board drivers from c606-oss (GPL-3.0-or-later), see README.md in this folder.
idf_component_register(
  SRCS lcd.c backlight.c touch.c nrf_link.c gps.c gps_aid_protocol.c epo.c sdcard.c ui_port.c usb_msc.c
  INCLUDE_DIRS "."
  REQUIRES esp_lcd esp_driver_gpio esp_driver_ledc esp_driver_uart esp_driver_i2c
           esp_driver_sdmmc sdmmc fatfs vfs esp_timer lvgl esp_tinyusb hal)
