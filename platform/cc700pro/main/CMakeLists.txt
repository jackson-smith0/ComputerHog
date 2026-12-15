get_filename_component(root "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
idf_component_register(
  SRCS main.cpp device_inputs.cpp fat_storage.cpp ble_nimble.cpp
  INCLUDE_DIRS "${root}"
  REQUIRES board hog lvgl esp_timer freertos bt)
# No -Wpedantic here: the ESP-IDF headers this file includes use anonymous structs.
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)
