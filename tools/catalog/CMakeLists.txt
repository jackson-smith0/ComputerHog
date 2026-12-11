add_executable(hog_catalog main.cpp)
target_link_libraries(hog_catalog PRIVATE hog_ui cjson)
target_compile_definitions(hog_catalog PRIVATE
  HOG_SAMPLE_RIDE="${PROJECT_SOURCE_DIR}/tests/fixtures/synthetic_ride.gpx")
hog_set_warnings(hog_catalog)
