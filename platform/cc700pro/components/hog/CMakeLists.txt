# ComputerHog's portable code (core/, hal/, ui/) as one ESP-IDF component, built from the same
# files as the host build and with the same warning flags.
get_filename_component(root "${CMAKE_CURRENT_LIST_DIR}/../../../.." ABSOLUTE)
file(GLOB_RECURSE core_srcs "${root}/core/*.cpp")
file(GLOB ui_srcs "${root}/ui/*.cpp" "${root}/ui/fonts/*.cpp" "${root}/ui/fonts/*.c"
     "${root}/ui/images/*.c")
# The Mapsforge reader from c606-oss is plain C; it uses the real ESP-IDF headers here, not the
# host stand-ins in core/map/mapsforge/host.
set(mapfile_src "${root}/core/map/mapsforge/mapfile.c")
idf_component_register(
  SRCS ${core_srcs} ${ui_srcs} ${mapfile_src} "${root}/hal/input.cpp" "${root}/hal/mem_storage.cpp"
       "${root}/hal/ble_central.cpp"
  INCLUDE_DIRS "${root}"
  REQUIRES lvgl tinyxml2 json log esp_common heap)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Wpedantic -Werror)
# ESP_LOGx in the C reader uses ##__VA_ARGS__, which -Wpedantic rejects.
set_source_files_properties(${mapfile_src} PROPERTIES COMPILE_OPTIONS "-Wno-pedantic")
# The street map is drawn per point and per pixel row, so its code is built for speed rather
# than size (the rest of the image stays -Os).
file(GLOB map_srcs "${root}/core/map/*.cpp")
set_property(SOURCE ${map_srcs} ${mapfile_src} APPEND PROPERTY COMPILE_OPTIONS "-O2")
