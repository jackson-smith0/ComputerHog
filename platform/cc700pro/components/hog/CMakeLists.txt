# ComputerHog's portable code (core/, hal/, ui/) as one ESP-IDF component, built from the same
# files as the host build and with the same warning flags.
get_filename_component(root "${CMAKE_CURRENT_LIST_DIR}/../../../.." ABSOLUTE)
file(GLOB_RECURSE core_srcs "${root}/core/*.cpp")
file(GLOB ui_srcs "${root}/ui/*.cpp" "${root}/ui/fonts/*.cpp" "${root}/ui/fonts/*.c"
     "${root}/ui/images/*.c")
idf_component_register(
  SRCS ${core_srcs} ${ui_srcs} "${root}/hal/input.cpp" "${root}/hal/mem_storage.cpp"
       "${root}/hal/ble_central.cpp"
  INCLUDE_DIRS "${root}"
  REQUIRES lvgl tinyxml2 json)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Wpedantic -Werror)
