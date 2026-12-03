# The recorder (m5-mix.md, ADR 0009): one recording of the master, after its effects, played back over it.
# Kind JIM_MODULE_RECORDER; it draws its own screen (the UI kit).
add_library(jim_engine_recorder STATIC recorder.c)
target_include_directories(jim_engine_recorder PUBLIC include)
target_link_libraries(jim_engine_recorder PUBLIC jim_engine_api jim_dsp jim_ui)
