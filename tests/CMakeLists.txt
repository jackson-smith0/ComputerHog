add_executable(hog_tests
  test_main.cpp
  test_smoke.cpp
  test_geo.cpp
  test_ride_timer.cpp
  test_distance.cpp
  test_stats.cpp
  test_elevation.cpp
  test_ble_parsers.cpp
  test_sensor_manager.cpp
  test_ride_engine.cpp
  test_fields.cpp
  test_gpx.cpp
  test_replay.cpp
  test_input.cpp
  test_layout.cpp
  test_pages_file.cpp
  test_route_geometry.cpp
  test_storage.cpp
  test_lap.cpp
  test_fit.cpp
  test_recorder.cpp
  test_settings_file.cpp
  test_course.cpp
  test_cues.cpp
  test_route_tracker.cpp
  test_climbs.cpp
  test_navigator.cpp
  test_prompter.cpp
  test_route_library.cpp
  test_route_summary.cpp
  test_rwgps_sync.cpp
  test_crc32.cpp
  test_route_receiver.cpp
  test_nav_robustness.cpp
  test_ride_index.cpp
  test_sync_server.cpp
  test_transfer_service.cpp
  test_phone_pairing.cpp
  test_ws.cpp
  test_cc700pro_inputs.cpp
  test_cc700pro_sounds.cpp
  test_update.cpp
  test_wifi_manager.cpp
  test_power_log.cpp
  test_map_render.cpp
  test_mapsforge.cpp
  map_fixtures.cpp
  ${PROJECT_SOURCE_DIR}/platform/cc700pro/main/buzzer_sounds.cpp
  ${PROJECT_SOURCE_DIR}/platform/cc700pro/main/device_inputs.cpp
  ${PROJECT_SOURCE_DIR}/platform/cc700pro/main/fat_storage.cpp
  ride_fixtures.cpp
  alloc_counter.cpp)
target_link_libraries(hog_tests PRIVATE hog_core hog_layout hog_host doctest::doctest cjson)
# Project code builds without exceptions (as on ESP-IDF); REQUIRE then aborts the run on failure.
target_compile_definitions(hog_tests PRIVATE DOCTEST_CONFIG_NO_EXCEPTIONS_BUT_WITH_ALL_ASSERTS)
target_compile_definitions(hog_tests PRIVATE HOG_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures"
  HOG_BUILD_DIR="${CMAKE_BINARY_DIR}")
hog_set_warnings(hog_tests)
add_test(NAME hog_tests COMMAND hog_tests)
set_tests_properties(hog_tests PROPERTIES FIXTURES_SETUP fit_sample)

# Golden Bluetooth transfer frames made by the route sender's own encoder
# (tools/phone/protocol.js), so the C++ receiver is tested against the real page.
find_program(NODE_EXECUTABLE node)
if(NODE_EXECUTABLE)
  set(frames ${CMAKE_BINARY_DIR}/route_frames)
  set(make_frames ${PROJECT_SOURCE_DIR}/tools/phone/make_frames.cjs)
  add_test(NAME route_frames COMMAND ${CMAKE_COMMAND} -E chdir ${CMAKE_CURRENT_SOURCE_DIR}/fixtures
    sh -c "mkdir -p ${frames} && \
      ${NODE_EXECUTABLE} ${make_frames} nav_route.gpx gpx 'Sunday loop' 180 ${frames}/gpx.frames && \
      ${NODE_EXECUTABLE} ${make_frames} nav_route_cues.tcx tcx 'Col du Test' 180 ${frames}/tcx.frames && \
      ${NODE_EXECUTABLE} ${make_frames} nav_route.fit fit course 180 ${frames}/fit.frames && \
      ${NODE_EXECUTABLE} ${make_frames} phone_settings.json settings settings.json 180 ${frames}/settings.frames && \
      ${NODE_EXECUTABLE} ${make_frames} --sync 2024-01-01-000000.fit ${frames}/sync.frames")
  # Ordering only: if Node fails, hog_tests still runs and its golden-frame test says why.
  set_tests_properties(hog_tests PROPERTIES DEPENDS route_frames)
  target_compile_definitions(hog_tests PRIVATE HOG_HAVE_NODE=1)

  add_test(NAME strava_relay COMMAND ${NODE_EXECUTABLE} --test
    ${PROJECT_SOURCE_DIR}/tools/strava_relay/test/worker_test.mjs)

  add_test(NAME phone_page
    COMMAND ${NODE_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tools/phone/test/phone_test.cjs
            ${PROJECT_SOURCE_DIR}/tools/phone ${CMAKE_CURRENT_SOURCE_DIR}/fixtures)
  set_tests_properties(phone_page PROPERTIES SKIP_RETURN_CODE 77)
endif()

# Independent decode of FIT files written by our encoder (skipped without Python fitdecode).
find_package(Python3 COMPONENTS Interpreter)
if(Python3_FOUND)
  add_test(NAME fit_sample_decodes
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/fit_check.py ${CMAKE_BINARY_DIR}/fit_sample.fit
            --expect count.record=4 --expect count.lap=1 --expect count.session=1
            --expect count.activity=1 --expect session.total_distance=16 --expect session.avg_power=200
            --expect session.total_timer_time=3 --expect session.normalized_power=200
            --expect session.sport=cycling --expect session.sub_sport=road --expect session.num_laps=1
            --expect session.total_ascent=12 --expect session.total_work=600
            --expect file_id.type=activity --expect record.first.altitude=250)
  set_tests_properties(fit_sample_decodes PROPERTIES SKIP_RETURN_CODE 77 FIXTURES_REQUIRED fit_sample)
  add_test(NAME fit_recorded_ride_decodes
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/fit_check.py ${CMAKE_BINARY_DIR}/recorded_ride.fit
            --expect count.lap=3 --expect count.session=1 --expect session.num_laps=3
            --expect session.total_distance=12950 --expect session.sport=cycling)
  add_test(NAME fit_recovered_ride_decodes
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/fit_check.py ${CMAKE_BINARY_DIR}/recovered_ride.fit
            --expect count.lap=2 --expect count.session=1 --expect count.activity=1)
  set_tests_properties(fit_recorded_ride_decodes fit_recovered_ride_decodes PROPERTIES
    SKIP_RETURN_CODE 77 FIXTURES_REQUIRED fit_sample)
  # The device first-contact script (chip checks, backup, verify) against a fake esptool.
  add_test(NAME first_contact_script
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/device/test_first_contact.py)
  add_test(NAME boot_log_script
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/device/test_boot_log.py)
  # Wi-Fi update tools: key, signatures, and a push to a fake unit (skipped without cryptography).
  add_test(NAME ota_tools
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/device/test_ota_tools.py)
  set_tests_properties(ota_tools PROPERTIES SKIP_RETURN_CODE 77)
  # Battery life report from the unit's power logs.
  add_test(NAME battery_report
    COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tools/power/test_battery_report.py)
endif()

if(HOG_BUILD_SIM)
  add_executable(hog_ui_smoke test_ui_smoke.cpp)
  find_package(Threads REQUIRED)
  target_link_libraries(hog_ui_smoke PRIVATE hog_ui doctest::doctest Threads::Threads)
  target_compile_definitions(hog_ui_smoke PRIVATE DOCTEST_CONFIG_NO_EXCEPTIONS_BUT_WITH_ALL_ASSERTS
    HOG_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
  hog_set_warnings(hog_ui_smoke)
  add_test(NAME hog_ui_smoke COMMAND hog_ui_smoke)
endif()

if(HOG_BUILD_SIM)
  add_test(NAME sim_screenshots
    COMMAND ${CMAKE_COMMAND} -DSIM=$<TARGET_FILE:hog_sim> -DOUT=${CMAKE_BINARY_DIR}/screens
            -P ${CMAKE_CURRENT_SOURCE_DIR}/test_sim_screenshots.cmake)
endif()

if(HOG_BUILD_SIM)
  add_test(NAME readme_screens_current
    COMMAND ${CMAKE_COMMAND} -DSIM=$<TARGET_FILE:hog_sim> -DOUT=${CMAKE_BINARY_DIR}/readme_screens
            -DDOCS=${PROJECT_SOURCE_DIR}/docs/screens -DFIXTURES=${CMAKE_CURRENT_SOURCE_DIR}/fixtures
            -P ${CMAKE_CURRENT_SOURCE_DIR}/test_readme_screens.cmake)
endif()

if(HOG_BUILD_SIM)
  add_test(NAME sim_custom_pages
    COMMAND ${CMAKE_COMMAND} -DSIM=$<TARGET_FILE:hog_sim> -DOUT=${CMAKE_BINARY_DIR}/custom_pages
            -DPAGES=${CMAKE_CURRENT_SOURCE_DIR}/fixtures/pages_custom.json
            -P ${CMAKE_CURRENT_SOURCE_DIR}/test_sim_custom_pages.cmake)
endif()

if(HOG_BUILD_SIM)
  add_test(NAME page_editor_catalog_current
    COMMAND ${CMAKE_COMMAND} -DCATALOG=$<TARGET_FILE:hog_catalog>
            -DOUT=${CMAKE_BINARY_DIR}/catalog.js -DEDITOR=${PROJECT_SOURCE_DIR}/tools/page_editor
            -P ${CMAKE_CURRENT_SOURCE_DIR}/test_editor_catalog.cmake)
endif()

if(HOG_BUILD_SIM AND NODE_EXECUTABLE)
  add_test(NAME page_editor
    COMMAND ${NODE_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tools/page_editor/test/editor_test.cjs
            ${PROJECT_SOURCE_DIR}/tools/page_editor ${CMAKE_BINARY_DIR}/page_editor $<TARGET_FILE:hog_sim>)
  set_tests_properties(page_editor PROPERTIES SKIP_RETURN_CODE 77)
endif()

if(HOG_BUILD_SIM AND Python3_FOUND)
  add_test(NAME sim_record
    COMMAND ${CMAKE_COMMAND} -DSIM=$<TARGET_FILE:hog_sim> -DDATA=${CMAKE_BINARY_DIR}/sim_record
            -DPYTHON=${Python3_EXECUTABLE} -DCHECK=${CMAKE_CURRENT_SOURCE_DIR}/fit_check.py
            -P ${CMAKE_CURRENT_SOURCE_DIR}/test_sim_record.cmake)
endif()

if(HOG_BUILD_SIM)
  add_test(NAME sim_nav
    COMMAND ${CMAKE_COMMAND} -DSIM=$<TARGET_FILE:hog_sim> -DFIXTURES=${CMAKE_CURRENT_SOURCE_DIR}/fixtures
            -P ${CMAKE_CURRENT_SOURCE_DIR}/test_sim_nav.cmake)
endif()

if(HOG_BUILD_SIM AND NODE_EXECUTABLE)
  set(bridge_python "")
  if(Python3_FOUND)
    set(bridge_python ${Python3_EXECUTABLE})
  endif()
  add_test(NAME sim_bridge
    COMMAND ${CMAKE_COMMAND} -DSIM=$<TARGET_FILE:hog_sim> -DDATA=${CMAKE_BINARY_DIR}/sim_bridge
            -DNODE=${NODE_EXECUTABLE} -DCLIENT=${CMAKE_CURRENT_SOURCE_DIR}/sim_bridge_client.mjs
            -DPHONE=${PROJECT_SOURCE_DIR}/tools/phone -DSETTINGS=${CMAKE_CURRENT_SOURCE_DIR}/fixtures/phone_settings.json
            -DPYTHON=${bridge_python} -DCHECK=${CMAKE_CURRENT_SOURCE_DIR}/fit_check.py
            -P ${CMAKE_CURRENT_SOURCE_DIR}/test_sim_bridge.cmake)
  set_tests_properties(sim_bridge PROPERTIES TIMEOUT 120)
endif()

# Writes the map test town as OSM XML for tools/map/make_town_map.sh.
add_executable(town_osm tools/town_osm_main.cpp map_fixtures.cpp)
target_link_libraries(town_osm PRIVATE hog_core)
hog_set_warnings(town_osm)
