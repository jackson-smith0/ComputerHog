# Host (desktop) implementations of hal interfaces, used by the simulator and tests.
add_library(hog_host STATIC dir_storage.cpp sha1.cpp ws_server.cpp)
target_link_libraries(hog_host PUBLIC hog_core)
hog_set_warnings(hog_host)
