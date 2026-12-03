# Endless (M5, docs/plans/m5-time.md): the OP-1's quick step sequencer, a note effect (JIM_MODULE_NOTE, ABI 6). It
# draws its own page (the UI kit).
add_library(jim_engine_endless STATIC endless.c)
target_include_directories(jim_engine_endless PUBLIC include)
target_link_libraries(jim_engine_endless PUBLIC jim_engine_api jim_dsp jim_ui)
