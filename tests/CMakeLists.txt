add_executable(hog_tests
  test_main.cpp
  test_smoke.cpp
  test_geo.cpp
  test_ride_timer.cpp
  test_distance.cpp
  test_stats.cpp
  test_elevation.cpp
  test_ble_parsers.cpp
  test_ride_engine.cpp
  test_fields.cpp
  test_gpx.cpp
  test_replay.cpp
  test_input.cpp
  test_layout.cpp
  test_pages_file.cpp
  test_storage.cpp
  test_lap.cpp)
target_link_libraries(hog_tests PRIVATE hog_core hog_layout hog_host doctest::doctest)
# Project code builds without exceptions (as on ESP-IDF); REQUIRE then aborts the run on failure.
target_compile_definitions(hog_tests PRIVATE DOCTEST_CONFIG_NO_EXCEPTIONS_BUT_WITH_ALL_ASSERTS)
target_compile_definitions(hog_tests PRIVATE HOG_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
hog_set_warnings(hog_tests)
add_test(NAME hog_tests COMMAND hog_tests)

if(HOG_BUILD_SIM)
  add_executable(hog_ui_smoke test_ui_smoke.cpp)
  target_link_libraries(hog_ui_smoke PRIVATE hog_ui doctest::doctest)
  target_compile_definitions(hog_ui_smoke PRIVATE DOCTEST_CONFIG_NO_EXCEPTIONS_BUT_WITH_ALL_ASSERTS)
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
            -DDOCS=${PROJECT_SOURCE_DIR}/docs/screens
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

find_program(NODE_EXECUTABLE node)
if(HOG_BUILD_SIM AND NODE_EXECUTABLE)
  add_test(NAME page_editor
    COMMAND ${NODE_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tools/page_editor/test/editor_test.cjs
            ${PROJECT_SOURCE_DIR}/tools/page_editor ${CMAKE_BINARY_DIR}/page_editor $<TARGET_FILE:hog_sim>)
  set_tests_properties(page_editor PROPERTIES SKIP_RETURN_CODE 77)
endif()
