FetchContent_MakeAvailable(stb)

add_executable(hog_sim main.cpp headless.cpp sdl_input.cpp phone_bridge.cpp)
target_include_directories(hog_sim SYSTEM PRIVATE ${stb_SOURCE_DIR} ${SDL2_INCLUDE_DIRS})
target_link_libraries(hog_sim PRIVATE hog_ui hog_host ${SDL2_LIBRARIES})
target_compile_definitions(hog_sim PRIVATE
  HOG_DEFAULT_REPLAY="${PROJECT_SOURCE_DIR}/tests/fixtures/synthetic_ride.gpx")
hog_set_warnings(hog_sim)
