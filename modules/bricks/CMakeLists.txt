add_library(jim_engine_bricks STATIC bricks.c screen.c)
target_include_directories(jim_engine_bricks PUBLIC include)
target_link_libraries(jim_engine_bricks PUBLIC jim_engine_api jim_dsp jim_gfx jim_ui)
