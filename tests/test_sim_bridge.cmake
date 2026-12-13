# Records a ride with the simulator, then pulls it through the phone bridge (sim_bridge_client.mjs)
# and decodes the pulled file with fitdecode.
# Usage: cmake -DSIM=<hog_sim> -DDATA=<dir> -DNODE=<node> -DCLIENT=<mjs> -DPHONE=<tools/phone>
#              -DSETTINGS=<settings.json> -DPYTHON=<python3> -DCHECK=<fit_check.py> -P test_sim_bridge.cmake
file(REMOVE_RECURSE "${DATA}")
execute_process(COMMAND "${SIM}" --headless --record --data-dir "${DATA}" RESULT_VARIABLE rc OUTPUT_QUIET)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "hog_sim --record exited with ${rc}")
endif()
execute_process(COMMAND "${NODE}" "${CLIENT}" "${SIM}" "${DATA}" "${PHONE}" "${SETTINGS}" RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "the bridge check failed")
endif()
if(PYTHON)
  execute_process(COMMAND "${PYTHON}" "${CHECK}" "${DATA}/pulled.fit" --expect count.session=1
                          --expect session.total_distance=13200 RESULT_VARIABLE rc)
  if(NOT rc EQUAL 0 AND NOT rc EQUAL 77)
    message(FATAL_ERROR "the pulled FIT file did not pass fit_check.py")
  endif()
endif()
