# The line in (E212): an input module hearing the line input jack, passed through; its page a scope and its gain.
add_library(jim_engine_input_line STATIC input_line.c)
target_include_directories(jim_engine_input_line PUBLIC include)
target_link_libraries(jim_engine_input_line PUBLIC jim_engine_api jim_dsp jim_ui)
