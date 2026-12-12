# The chord: a note effect (JIM_MODULE_NOTE). Its page is the kit's blocks, its picture the chord.
add_library(jim_engine_chord STATIC chord.c)
target_include_directories(jim_engine_chord PUBLIC include)
target_link_libraries(jim_engine_chord PUBLIC jim_engine_api jim_dsp jim_gfx jim_ui)

# Its tests (docs/modules.md): built and run on the host and in the Blackfin simulator, as `jimos module test`.
# DEVICE_CHECK: under two seconds in the Blackfin simulator, so it runs beside the core's own in `scripts/check.sh
# --device` (cmake/jim_module.cmake).
jim_module_test(test_chord tests/test_chord.c LIBS jim_engine_chord jim_ui jim_gfx DEVICE_CHECK)
