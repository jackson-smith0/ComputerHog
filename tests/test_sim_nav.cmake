# Rides the fixture route in the simulator and checks the navigation events it prints.
# Usage: cmake -DSIM=<hog_sim> -DFIXTURES=<tests/fixtures> -P test_sim_nav.cmake
execute_process(COMMAND "${SIM}" --headless --nav-check --route "${FIXTURES}/nav_route.gpx"
                        --replay "${FIXTURES}/nav_ride.gpx"
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
message(STATUS "${out}${err}")
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "hog_sim --nav-check exited with ${rc}")
endif()
foreach(want "off course at" "back on course at" "wrong way at" "finished")
  string(FIND "${out}" "${want}" at)
  if(at EQUAL -1)
    message(FATAL_ERROR "no \"${want}\" event in the output")
  endif()
endforeach()
string(REGEX MATCHALL "announced at" turns "${out}")
list(LENGTH turns n)
if(n LESS 6)
  message(FATAL_ERROR "only ${n} turns were announced")
endif()
