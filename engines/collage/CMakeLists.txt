add_library(jim_engine_collage STATIC collage.c screen.c)
target_include_directories(jim_engine_collage PUBLIC include)
target_link_libraries(jim_engine_collage PUBLIC jim_engine_api jim_dsp jim_gfx jim_ui)
