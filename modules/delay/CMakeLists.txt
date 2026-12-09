# The delay (M5, docs/plans/m5-effects.md): a stereo tape-like delay. Kind JIM_MODULE_EFFECT, a channel's insert or
# the master's; its lines in bulk memory (SDRAM on the unit), read and written in bursts (jim/dsp/ring.h).
add_library(jim_engine_delay STATIC delay.c)
target_include_directories(jim_engine_delay PUBLIC include)
target_link_libraries(jim_engine_delay PUBLIC jim_engine_api jim_dsp)

# Its tests (docs/modules.md): built and run on the host and in the Blackfin simulator, as `jimos module test`.
jim_module_test(test_delay tests/test_delay.c LIBS jim_engine_delay jim_engine_gears jim_runtime jim_scenarios SHARDS_BFIN 7)
