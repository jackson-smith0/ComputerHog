get_filename_component(root "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
# The public half of the update signing key (tools/ota/make_key.py). Without it the firmware
# builds, but refuses every update over Wi-Fi.
set(update_key "${CMAKE_CURRENT_LIST_DIR}/update_key.pub.pem")
set(embed)
# Configure again when the key appears or goes away.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${update_key}")
if(EXISTS "${update_key}")
  set(embed EMBED_TXTFILES update_key.pub.pem)
else()
  message(WARNING "No ${update_key}: this build will refuse Wi-Fi updates (see tools/ota/README.md)")
endif()
idf_component_register(
  SRCS main.cpp device_inputs.cpp fat_storage.cpp wifi_esp.cpp https_fetch.cpp http_client_esp.cpp ota_updater.cpp
       ble_nimble.cpp ble_phone.cpp buzzer_sounds.cpp power.cpp
  INCLUDE_DIRS "${root}"
  REQUIRES board hog lvgl esp_timer freertos esp_wifi esp_netif esp_event esp_http_client
           esp_http_server app_update mbedtls esp_app_format bt esp_pm
  ${embed})
if(EXISTS "${update_key}")
  target_compile_definitions(${COMPONENT_LIB} PRIVATE HOG_UPDATE_KEY=1)
endif()
# HOG_TEST_CRASH=1 builds firmware that crashes at every start, to check on the unit that a bad
# update rolls back by itself. Only ever install it over Wi-Fi (tools/ota/README.md).
if("$ENV{HOG_TEST_CRASH}" STREQUAL "1")
  target_compile_definitions(${COMPONENT_LIB} PRIVATE HOG_TEST_CRASH=1)
endif()
# HOG_TEST_SOUNDS=1 builds firmware that plays every buzzer sound once at each start, with its
# number in the log (buzzer_sounds.hpp), to find out which sounds this unit's helper chip makes.
if("$ENV{HOG_TEST_SOUNDS}" STREQUAL "1")
  target_compile_definitions(${COMPONENT_LIB} PRIVATE HOG_TEST_SOUNDS=1)
endif()
# No -Wpedantic here: the ESP-IDF headers this file includes use anonymous structs.
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)
