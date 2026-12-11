include(FetchContent)

# Third-party code is SYSTEM, so its headers' warnings (tinyxml2 under TINYXML2_DEBUG in Debug
# builds, for example) are not errors under our -Werror. LVGL is left out so that use of its
# deprecated API still fails our build.
#
# Each dependency is fetched shallow by tag, and hog_check_pin() then checks the checkout is the
# commit below, so a moved tag fails the configure instead of building other code.

FetchContent_Declare(doctest
  GIT_REPOSITORY https://github.com/doctest/doctest.git
  GIT_TAG v2.5.3
  GIT_SHALLOW TRUE
  SYSTEM)
set(HOG_PIN_doctest 2d0a9359a60c51affe2a9bebb1be1dca47868151)

FetchContent_Declare(tinyxml2
  GIT_REPOSITORY https://github.com/leethomason/tinyxml2.git
  GIT_TAG 11.0.0
  GIT_SHALLOW TRUE
  SYSTEM)
set(HOG_PIN_tinyxml2 9148bdf719e997d1f474be6bcc7943881046dba1)

FetchContent_Declare(lvgl
  GIT_REPOSITORY https://github.com/lvgl/lvgl.git
  GIT_TAG v9.6.0
  GIT_SHALLOW TRUE)
set(HOG_PIN_lvgl 80ca777e37a2b176770726a02e07a6fb79ef0b39)

FetchContent_Declare(stb
  GIT_REPOSITORY https://github.com/nothings/stb.git
  GIT_TAG 6b5799bae8a1fe3792691ef4b72ae26434c3e799
  SYSTEM)

# cJSON: built from its single source file (ESP-IDF ships the same library).
FetchContent_Declare(cjson
  GIT_REPOSITORY https://github.com/DaveGamble/cJSON.git
  GIT_TAG v1.7.19
  GIT_SHALLOW TRUE
  SOURCE_SUBDIR do-not-add)
set(HOG_PIN_cjson c859b25da02955fef659d658b8f324b5cde87be3)

# Call after FetchContent_MakeAvailable(<name>).
function(hog_check_pin name)
  find_package(Git QUIET REQUIRED)
  execute_process(COMMAND ${GIT_EXECUTABLE} rev-parse HEAD
    WORKING_DIRECTORY ${${name}_SOURCE_DIR}
    OUTPUT_VARIABLE head OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE rc)
  if(NOT rc EQUAL 0 OR NOT head STREQUAL HOG_PIN_${name})
    message(FATAL_ERROR "${name} is at '${head}', expected ${HOG_PIN_${name}}. "
      "The tag may have moved: check the new commit and update cmake/deps.cmake.")
  endif()
endfunction()
