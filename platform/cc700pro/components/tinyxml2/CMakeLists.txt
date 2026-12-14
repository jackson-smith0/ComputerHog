# tinyxml2, fetched by ../../CMakeLists.txt at the commit pinned in cmake/deps.cmake.
idf_build_get_property(build_dir BUILD_DIR)
set(src "${build_dir}/_deps/tinyxml2-src")
idf_component_register(SRCS "${src}/tinyxml2.cpp" INCLUDE_DIRS "${src}")
