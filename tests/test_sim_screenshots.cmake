# Runs the simulator headless and checks that every page, theme and time produced a PNG.
# Usage: cmake -DSIM=<hog_sim> -DOUT=<dir> -P test_sim_screenshots.cmake
if(NOT SIM OR NOT OUT)
  message(FATAL_ERROR "SIM and OUT are required")
endif()
file(REMOVE_RECURSE "${OUT}")
execute_process(
  COMMAND "${SIM}" --headless --at 300,900,1230 --out "${OUT}"
  RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "hog_sim exited with ${rc}")
endif()
file(GLOB pngs "${OUT}/*.png")
list(LENGTH pngs n)
if(NOT n EQUAL 30)
  message(FATAL_ERROR "expected 30 screenshots (5 pages x 2 themes x 3 times), found ${n}")
endif()
foreach(page RIDE MAP POWER CLIMB TIME)
  foreach(theme light dark)
    foreach(sec 300 900 1230)
      if(NOT EXISTS "${OUT}/${page}-${theme}-${sec}s.png")
        message(FATAL_ERROR "missing ${page}-${theme}-${sec}s.png")
      endif()
    endforeach()
  endforeach()
endforeach()
message(STATUS "30 screenshots in ${OUT}")

# --scale 2 doubles the image with nearest-neighbour pixels: PNG IHDR width/height 480x640.
set(scaled "${OUT}/scaled")
execute_process(
  COMMAND "${SIM}" --headless --at 900 --scale 2 --out "${scaled}"
  RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "hog_sim --scale 2 exited with ${rc}")
endif()
file(READ "${scaled}/RIDE-light-900s.png" ihdr OFFSET 16 LIMIT 8 HEX)
if(NOT ihdr STREQUAL "000001e000000280")
  message(FATAL_ERROR "expected a 480x640 PNG, IHDR size bytes ${ihdr}")
endif()
