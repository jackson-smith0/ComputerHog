# Records the whole built-in ride with the simulator, then decodes the FIT file with fitdecode.
# Usage: cmake -DSIM=<hog_sim> -DDATA=<dir> -DPYTHON=<python3> -DCHECK=<fit_check.py> -P test_sim_record.cmake
file(REMOVE_RECURSE "${DATA}")
execute_process(COMMAND "${SIM}" --headless --record --data-dir "${DATA}" RESULT_VARIABLE rc
                OUTPUT_VARIABLE out)
message(STATUS "${out}")
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "hog_sim --record exited with ${rc}")
endif()
file(GLOB fits "${DATA}/rides/*.fit")
list(LENGTH fits n)
if(NOT n EQUAL 1)
  message(FATAL_ERROR "expected one ride in ${DATA}/rides, found ${n}")
endif()
if(EXISTS "${DATA}/rides/current.fit" OR EXISTS "${DATA}/rides/current.state")
  message(FATAL_ERROR "the in-progress files were left behind")
endif()
# Laps at 10 and 20 minutes plus the last one. Distance matches the replay test (13.2 km).
execute_process(COMMAND "${PYTHON}" "${CHECK}" ${fits} --expect count.lap=3 --expect session.num_laps=3
                        --expect session.total_distance=13200 --expect count.session=1
                RESULT_VARIABLE rc)
if(rc EQUAL 77)
  message(STATUS "fitdecode not installed: decode check skipped")
elseif(NOT rc EQUAL 0)
  message(FATAL_ERROR "the recorded FIT file did not pass fit_check.py")
endif()
