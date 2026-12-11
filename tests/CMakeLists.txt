add_executable(hog_tests
  test_main.cpp
  test_smoke.cpp
  test_geo.cpp
  test_ride_timer.cpp
  test_distance.cpp)
target_link_libraries(hog_tests PRIVATE hog_core doctest::doctest)
hog_set_warnings(hog_tests)
add_test(NAME hog_tests COMMAND hog_tests)
