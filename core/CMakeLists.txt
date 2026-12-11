add_library(hog_core STATIC
  util/geo.cpp
  ride/ride_timer.cpp
  ride/distance.cpp)
target_include_directories(hog_core PUBLIC ${PROJECT_SOURCE_DIR})
hog_set_warnings(hog_core)
