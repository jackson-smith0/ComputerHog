cmake_minimum_required(VERSION 3.24)
project(ComputerHog LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(HOG_BUILD_TESTS "Build host unit tests" ON)
option(HOG_BUILD_SIM "Build the LVGL desktop simulator" ON)

include(cmake/warnings.cmake)
include(cmake/deps.cmake)

set(tinyxml2_BUILD_TESTING OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(tinyxml2)

add_subdirectory(core)

if(HOG_BUILD_SIM)
  find_package(SDL2 QUIET)
  if(NOT SDL2_FOUND)
    message(STATUS "SDL2 not found: simulator disabled")
    set(HOG_BUILD_SIM OFF)
  endif()
endif()

if(HOG_BUILD_SIM)
  set(LV_CONF_PATH "${PROJECT_SOURCE_DIR}/ui/lv_conf.h" CACHE PATH "" FORCE)
  set(LV_BUILD_CONF_PATH "${PROJECT_SOURCE_DIR}/ui/lv_conf.h" CACHE PATH "" FORCE)
  set(CONFIG_LV_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(CONFIG_LV_BUILD_DEMOS OFF CACHE BOOL "" FORCE)
  set(CONFIG_LV_USE_THORVG_INTERNAL OFF CACHE BOOL "" FORCE)
  FetchContent_MakeAvailable(lvgl)
  target_include_directories(lvgl PUBLIC ${SDL2_INCLUDE_DIRS})
  target_link_libraries(lvgl PUBLIC ${SDL2_LIBRARIES})
endif()

add_subdirectory(ui)
if(HOG_BUILD_SIM)
  add_subdirectory(platform/sim)
endif()

if(HOG_BUILD_TESTS)
  enable_testing()
  FetchContent_MakeAvailable(doctest)
  add_subdirectory(tests)
endif()
