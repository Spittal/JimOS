# The tape (docs/plans/tape.md): eight mono tracks in the big memory the host gives it, one tape velocity that
# playback, recording and the scrub follow. A module of kind JIM_MODULE_TAPE; it draws its own screen.
add_library(jim_engine_tape STATIC tape.c)
target_include_directories(jim_engine_tape PUBLIC include)
target_link_libraries(jim_engine_tape PUBLIC jim_engine_api jim_dsp jim_ui)
