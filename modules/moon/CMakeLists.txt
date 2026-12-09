# Moon: a tape echo (JIM_MODULE_EFFECT): a loop of tape in bulk memory (SDRAM on the unit), read by three heads in
# bursts (jim/dsp/ring.h), wow and flutter, a saturating, darkening record path; its picture astronauts on a moon.
add_library(jim_engine_moon STATIC moon.c)
target_include_directories(jim_engine_moon PUBLIC include)
target_link_libraries(jim_engine_moon PUBLIC jim_engine_api jim_dsp jim_ui)

# Its tests (docs/modules.md): built and run on the host and in the Blackfin simulator, as `jimos module test`.
jim_module_test(test_moon tests/test_moon.c LIBS jim_engine_moon jim_engine_gears jim_runtime jim_scenarios SHARDS_BFIN 6)
