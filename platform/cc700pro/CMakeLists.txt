# ESP-IDF project for the Geoid CC700 Pro. Build from this folder:
#   idf.py build        (or tools/build_firmware.sh from the repo root, which uses the ESP-IDF container)
# The image goes into the vendor's ota_0 slot with tools/device/flash_app.py; see README.md.
cmake_minimum_required(VERSION 3.16)

get_filename_component(HOG_ROOT "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)

# LVGL and tinyxml2 come from git at the same pinned commits as the host build (cmake/deps.cmake),
# instead of the ESP component registry, so firmware and simulator draw with the same LVGL.
include(FetchContent)
include(${HOG_ROOT}/cmake/deps.cmake)
set(FETCHCONTENT_BASE_DIR "${CMAKE_BINARY_DIR}/_deps")
FetchContent_Declare(lvgl_fw
  GIT_REPOSITORY https://github.com/lvgl/lvgl.git
  GIT_TAG v9.6.0
  GIT_SHALLOW TRUE
  SOURCE_DIR "${CMAKE_BINARY_DIR}/components/lvgl"
  SOURCE_SUBDIR do-not-add)
FetchContent_Declare(tinyxml2_fw
  GIT_REPOSITORY https://github.com/leethomason/tinyxml2.git
  GIT_TAG 11.0.0
  GIT_SHALLOW TRUE
  SOURCE_DIR "${CMAKE_BINARY_DIR}/_deps/tinyxml2-src"
  SOURCE_SUBDIR do-not-add)
# USB drive mode (board/usb_msc.c): Espressif's TinyUSB and its esp_tinyusb glue, the versions
# c606-oss used it with (esp_tinyusb 1.x), from git like the others rather than the registry.
FetchContent_Declare(tinyusb_fw
  GIT_REPOSITORY https://github.com/espressif/tinyusb.git
  GIT_TAG v0.18.0.6
  GIT_SHALLOW TRUE
  SOURCE_DIR "${CMAKE_BINARY_DIR}/components/tinyusb"
  SOURCE_SUBDIR do-not-add)
FetchContent_Declare(esp_usb_fw
  GIT_REPOSITORY https://github.com/espressif/esp-usb.git
  GIT_TAG 402c2cd1bf3befd23d6e62d1c5164cb84df2d6fb  # esp_tinyusb 1.7.6~1
  # Without the component manager nothing says esp_tinyusb needs tinyusb, so ESP-IDF would set
  # it up before tinyusb exists: name it in its REQUIRES.
  PATCH_COMMAND sed -i "s/REQUIRES fatfs vfs$/REQUIRES fatfs vfs tinyusb/" device/esp_tinyusb/CMakeLists.txt
  SOURCE_DIR "${CMAKE_BINARY_DIR}/_deps/esp-usb-src"
  SOURCE_SUBDIR do-not-add)
# SOURCE_SUBDIR names a folder that does not exist, so this only downloads: ESP-IDF builds them.
FetchContent_MakeAvailable(lvgl_fw tinyxml2_fw tinyusb_fw esp_usb_fw)
set(lvgl_SOURCE_DIR "${lvgl_fw_SOURCE_DIR}")
set(tinyxml2_SOURCE_DIR "${tinyxml2_fw_SOURCE_DIR}")
hog_check_pin(lvgl)
hog_check_pin(tinyxml2)
set(HOG_TINYXML2_DIR "${tinyxml2_fw_SOURCE_DIR}" CACHE INTERNAL "")

set(EXTRA_COMPONENT_DIRS
  "${CMAKE_CURRENT_LIST_DIR}/board"
  "${CMAKE_CURRENT_LIST_DIR}/components"
  "${CMAKE_BINARY_DIR}/components/lvgl"
  "${CMAKE_BINARY_DIR}/components/tinyusb"
  "${esp_usb_fw_SOURCE_DIR}/device/esp_tinyusb")

# The version the firmware reports (Settings > Updates) and compares with GitHub releases:
# HOG_VERSION when set (the release workflow sets the tag), otherwise git describe.
if(DEFINED ENV{HOG_VERSION} AND NOT "$ENV{HOG_VERSION}" STREQUAL "")
  set(PROJECT_VER "$ENV{HOG_VERSION}")
else()
  execute_process(
    COMMAND git -c safe.directory=* describe --tags --always --dirty
    WORKING_DIRECTORY "${HOG_ROOT}"
    OUTPUT_VARIABLE PROJECT_VER
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET)
  if(NOT PROJECT_VER)
    set(PROJECT_VER "0.0.0-dev")
  endif()
endif()

# Every component comes from ESP-IDF or from git above, so the component manager is off: it
# would otherwise look up esp_tinyusb's tinyusb dependency in the registry instead of using the
# pinned copy.
set(ENV{IDF_COMPONENT_MANAGER} "0")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# LVGL takes its settings from ui/lv_conf.h, through lv_conf/lv_conf.h, exactly as the simulator
# does. LV_KCONFIG_IGNORE keeps LVGL's Kconfig defaults out of it.
idf_build_set_property(COMPILE_OPTIONS "-DLV_KCONFIG_IGNORE" APPEND)
idf_build_set_property(COMPILE_OPTIONS "-I${CMAKE_CURRENT_LIST_DIR}/lv_conf" APPEND)

project(computerhog)

# LVGL 9.6's lv_bin_decoder.c prints an int with LV_PRIu32 in a warning, which is "%lu" here, and
# ESP-IDF builds components with -Werror=all. The code is only built with image compression on
# (LV_USE_RLE, for the startup screen's frames), so let that one warning through in LVGL alone.
idf_component_get_property(lvgl_lib lvgl COMPONENT_LIB)
target_compile_options(${lvgl_lib} PRIVATE "-Wno-error=format")
