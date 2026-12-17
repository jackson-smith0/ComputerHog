# Layout math has no LVGL dependency and is always built, so host tests can link it.
add_library(hog_layout STATIC layout.cpp pages_file.cpp config_checks.cpp)
target_link_libraries(hog_layout PUBLIC hog_core PRIVATE cjson)
hog_set_warnings(hog_layout)

if(HOG_BUILD_SIM)
  add_library(hog_fonts STATIC
    fonts/hog_num_96.c fonts/hog_num_72.c fonts/hog_num_56.c fonts/hog_num_44.c
    fonts/hog_num_32.c fonts/hog_num_24.c
    fonts/hog_text_18.c fonts/hog_text_14.c fonts/hog_text_12.c fonts/hog_title_38.c
    images/sir_loin_badge.c images/bike_icon.c
    images/heart_icon.c images/power_icon.c images/speed_cadence_icon.c
    images/heart_icon_20.c images/heart_icon_44.c
    images/speed_icon_16.c images/clock_icon_16.c images/hill_icon_16.c images/heart_icon_16.c
    images/power_icon_16.c images/speed_cadence_icon_16.c images/lap_icon_16.c
    images/route_icon_16.c images/device_icon_16.c
    images/splash_frames.c)
  target_link_libraries(hog_fonts PUBLIC lvgl)

  add_library(hog_ui STATIC
    theme.cpp
    fonts/fonts.cpp
    field_view.cpp
    status_bar.cpp
    cue_icon.cpp
    nav_banner.cpp
    map_layer.cpp
    route_pages.cpp
    route_list_screen.cpp
    route_detail_screen.cpp
    app_phone.cpp
    ride_screen.cpp
    choice_screen.cpp
    summary_screen.cpp
    home_screen.cpp
    splash_screen.cpp
    settings_screen.cpp
    keyboard_screen.cpp
    time_edit_screen.cpp
    sensors_screen.cpp
    page_editor.cpp
    app.cpp)
  target_link_libraries(hog_ui PUBLIC hog_layout hog_core hog_fonts lvgl)
  hog_set_warnings(hog_ui)
endif()
