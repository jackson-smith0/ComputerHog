add_library(hog_core STATIC
  util/geo.cpp
  ride/ride_timer.cpp
  ride/distance.cpp
  ride/stats.cpp
  ride/elevation.cpp
  sensors/ble_parsers.cpp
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
  transfer/crc32.cpp
  transfer/route_receiver.cpp
  transfer/ride_index.cpp
  nav/navigator.cpp
  nav/prompter.cpp
  replay/replay.cpp
  ${PROJECT_SOURCE_DIR}/hal/input.cpp
  ${PROJECT_SOURCE_DIR}/hal/mem_storage.cpp)
target_include_directories(hog_core PUBLIC ${PROJECT_SOURCE_DIR})
hog_set_warnings(hog_core)
target_link_libraries(hog_core PRIVATE tinyxml2::tinyxml2 cjson)
