# The page editor draws only what tools/page_editor/catalog.js says (cell boxes, font sizes,
# baselines, labels, sample values), so that file must match the C++ code exactly.
# Fix a failure by running tools/update_editor_catalog.sh and committing the result.
# Usage: cmake -DCATALOG=<hog_catalog> -DOUT=<file> -DEDITOR=<repo>/tools/page_editor -P ...
execute_process(COMMAND "${CATALOG}" "${OUT}" RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "hog_catalog exited with ${rc}")
endif()
if(NOT EXISTS "${EDITOR}/catalog.js")
  message(FATAL_ERROR "tools/page_editor/catalog.js is missing. Run tools/update_editor_catalog.sh.")
endif()
file(SHA256 "${OUT}" fresh)
file(SHA256 "${EDITOR}/catalog.js" committed)
if(NOT fresh STREQUAL committed)
  message(FATAL_ERROR "tools/page_editor/catalog.js is out of date with the C++ layouts. "
                      "Run tools/update_editor_catalog.sh and commit it.")
endif()

# The editor will be served by the device over Wi-Fi, so keep it small.
set(total 0)
foreach(f index.html editor.js editor.css catalog.js fonts.css)
  if(NOT EXISTS "${EDITOR}/${f}")
    message(FATAL_ERROR "tools/page_editor/${f} is missing")
  endif()
  file(SIZE "${EDITOR}/${f}" size)
  math(EXPR total "${total} + ${size}")
endforeach()
if(total GREATER 153600)
  message(FATAL_ERROR "page editor is ${total} bytes, over the 150 KB budget")
endif()
message(STATUS "page editor: ${total} bytes")
