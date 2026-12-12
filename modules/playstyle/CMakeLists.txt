# The synth channel's expression page (ADR 0020, section 3; E283): T2 in synth mode (JIM_MODULE_SYNTH_EXPRESSION).
# It draws its own page and makes no sound.
add_library(jim_engine_playstyle STATIC playstyle.c)
target_include_directories(jim_engine_playstyle PUBLIC include)
target_link_libraries(jim_engine_playstyle PUBLIC jim_engine_api jim_dsp jim_gfx jim_ui)

# Its tests (docs/modules.md): built and run on the host and in the Blackfin simulator, as `jimos module test`.
# DEVICE_CHECK: under two seconds in the Blackfin simulator, so it runs beside the core's own in `scripts/check.sh
# --device` (cmake/jim_module.cmake).
jim_module_test(test_playstyle tests/test_playstyle.c LIBS jim_engine_playstyle jim_ui DEVICE_CHECK)
