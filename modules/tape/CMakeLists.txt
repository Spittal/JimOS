# The tape (docs/further-reading/plans/tape.md): eight mono tracks in the big memory the host gives it, one tape velocity that
# playback, recording and the scrub follow. A module of kind JIM_MODULE_TAPE; it draws its own screen.
add_library(jim_engine_tape STATIC tape.c)
target_include_directories(jim_engine_tape PUBLIC include)
target_link_libraries(jim_engine_tape PUBLIC jim_engine_api jim_dsp jim_ui)

# On the unit L1 code is precious: the tape is compiled for size there, but for `process` (HOT in tape.c), the
# per-sample path.
if(JIM_TARGET STREQUAL "bfin-sim")
    set_source_files_properties(tape.c PROPERTIES COMPILE_OPTIONS -Os)
endif()

# Its tests (docs/modules.md): built and run on the host and in the Blackfin simulator, as `jimos module test`. The
# test calls the tape itself; its transport is the module host's transport alone (tests/support/module_host.h).
jim_module_test(test_tape tests/test_tape.c LIBS jim_engine_tape jim_ui jim_module_host SHARDS_BFIN 3)
