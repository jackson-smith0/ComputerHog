# Fails when docs/screens/ (shown in the README) no longer matches what the UI renders.
# Fix by running tools/update_screens.sh and committing docs/screens/.
# Usage: cmake -DSIM=<hog_sim> -DOUT=<dir> -DDOCS=<repo>/docs/screens -DFIXTURES=<tests/fixtures> -P test_readme_screens.cmake
file(REMOVE_RECURSE "${OUT}")
execute_process(COMMAND "${SIM}" --headless --at 900 --flow --scale 2 --out "${OUT}"
                        --route "${FIXTURES}/nav_route.gpx" --nav-replay "${FIXTURES}/nav_ride.gpx"
                        --maps "${FIXTURES}/maps" RESULT_VARIABLE rc
                OUTPUT_QUIET)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "hog_sim exited with ${rc}")
endif()
file(GLOB fresh RELATIVE "${OUT}" "${OUT}/*.png")
file(GLOB committed RELATIVE "${DOCS}" "${DOCS}/*.png")
list(SORT fresh)
list(SORT committed)
if(NOT fresh STREQUAL committed)
  message(FATAL_ERROR "docs/screens has [${committed}] but the UI renders [${fresh}]. "
                      "Run tools/update_screens.sh and commit docs/screens/.")
endif()
foreach(png ${fresh})
  file(SHA256 "${OUT}/${png}" a)
  file(SHA256 "${DOCS}/${png}" b)
  if(NOT a STREQUAL b)
    message(FATAL_ERROR "docs/screens/${png} is out of date with the UI. "
                        "Run tools/update_screens.sh and commit docs/screens/.")
  endif()
endforeach()
