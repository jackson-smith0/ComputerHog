# hog_sim --pages renders one screenshot per visible page, named after the page; a broken file
# falls back to the default pages and still renders.
# Usage: cmake -DSIM=<hog_sim> -DOUT=<dir> -DPAGES=<pages.json> -P test_sim_custom_pages.cmake
file(REMOVE_RECURSE "${OUT}")
execute_process(COMMAND "${SIM}" --pages "${PAGES}" --headless --at 900 --out "${OUT}/custom"
                RESULT_VARIABLE rc OUTPUT_QUIET)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "hog_sim --pages exited with ${rc}")
endif()
file(GLOB pngs RELATIVE "${OUT}/custom" "${OUT}/custom/*.png")
list(SORT pngs)
set(expected BIG-dark-900s.png BIG-light-900s.png EIGHT-dark-900s.png EIGHT-light-900s.png)
if(NOT pngs STREQUAL expected)
  message(FATAL_ERROR "expected [${expected}], got [${pngs}]")
endif()

file(WRITE "${OUT}/broken.json" "{\"version\": 1, \"pages\": [{\"layout\": \"hexagon\"}]}")
execute_process(COMMAND "${SIM}" --pages "${OUT}/broken.json" --headless --at 900 --out "${OUT}/broken"
                RESULT_VARIABLE rc OUTPUT_QUIET ERROR_VARIABLE err)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "hog_sim with a broken pages file exited with ${rc}")
endif()
if(NOT err MATCHES "unknown layout")
  message(FATAL_ERROR "expected the pages error on stderr, got: ${err}")
endif()
file(GLOB pngs "${OUT}/broken/*.png")
list(LENGTH pngs n)
if(NOT n EQUAL 8)
  message(FATAL_ERROR "broken pages file should fall back to the 4 default pages, got ${n} PNGs")
endif()
