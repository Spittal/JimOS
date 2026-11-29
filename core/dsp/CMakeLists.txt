add_library(jim_dsp STATIC src/osc_sine.c src/tables.c)
target_include_directories(jim_dsp PUBLIC include PRIVATE src)
