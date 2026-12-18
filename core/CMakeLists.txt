add_library(hog_core STATIC
  util/geo.cpp
  util/local_time.cpp
  ride/ride_timer.cpp
  ride/distance.cpp
  ride/stats.cpp
  ride/elevation.cpp
  sensors/ble_parsers.cpp
  sensors/sensor_manager.cpp
  ride/lap.cpp
  ride/ride_engine.cpp
  ride/fields.cpp
  record/fit.cpp
  record/fit_reader.cpp
  record/fit_scan.cpp
  record/recorder.cpp
  settings/settings_file.cpp
  io/gpx.cpp
  util/climb_totals.cpp
  nav/polyline.cpp
  nav/course.cpp
  nav/course_xml.cpp
  io/xml_scan.cpp
  nav/course_fit.cpp
  nav/cues.cpp
  nav/route_tracker.cpp
  nav/climbs.cpp
  nav/route_geometry.cpp
  nav/route_library.cpp
  nav/route_summary.cpp
  nav/rwgps_sync.cpp
  transfer/crc32.cpp
  transfer/route_receiver.cpp
  transfer/ride_index.cpp
  transfer/sync_server.cpp
  transfer/phone_link.cpp
  transfer/phone_pairing.cpp
  transfer/transfer_service.cpp
  nav/navigator.cpp
  nav/prompter.cpp
  replay/replay.cpp
  update/version.cpp
  update/release_info.cpp
  update/boot_guard.cpp
  net/wifi_manager.cpp
  map/map_feature.cpp
  map/map_style.cpp
  map/map_source.cpp
  map/map_camera.cpp
  map/raster.cpp
  map/map_renderer.cpp
  map/mapsforge_source.cpp
  map/map_reuse.cpp
  map/map_memory.cpp
  map/map_bench.cpp
  map/map_library.cpp
  power/power_log.cpp
  ${PROJECT_SOURCE_DIR}/hal/input.cpp
  ${PROJECT_SOURCE_DIR}/hal/mem_storage.cpp
  ${PROJECT_SOURCE_DIR}/hal/fake_wireless.cpp
  ${PROJECT_SOURCE_DIR}/hal/ble_central.cpp
  ${PROJECT_SOURCE_DIR}/hal/fake_ble_central.cpp)
target_include_directories(hog_core PUBLIC ${PROJECT_SOURCE_DIR})
hog_set_warnings(hog_core)
target_link_libraries(hog_core PRIVATE tinyxml2::tinyxml2 cjson)

# The Mapsforge file reader from c606-oss (core/map/mapsforge/README.md), plain C. On the host
# it finds stand-ins for the two ESP-IDF headers it includes.
add_library(hog_mapfile STATIC map/mapsforge/mapfile.c)
target_include_directories(hog_mapfile PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/map/mapsforge
  ${CMAKE_CURRENT_SOURCE_DIR}/map/mapsforge/host)
target_compile_options(hog_mapfile PRIVATE -Wall -Wextra -Werror)
target_link_libraries(hog_mapfile PRIVATE m)
target_link_libraries(hog_core PUBLIC hog_mapfile)
