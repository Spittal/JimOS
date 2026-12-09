add_library(jim_engine_fabric STATIC fabric.c wavetable.c screen.c)
target_include_directories(jim_engine_fabric PUBLIC include)
target_link_libraries(jim_engine_fabric PUBLIC jim_engine_api jim_dsp jim_gfx jim_ui)
