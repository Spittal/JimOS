# The drive (M4.3): the first effect module, a soft clipper with tone, mix and level. Kind JIM_MODULE_EFFECT, the
# same descriptor in a synth's effect slot and the master rack.
add_library(jim_engine_drive STATIC drive.c)
target_include_directories(jim_engine_drive PUBLIC include)
target_link_libraries(jim_engine_drive PUBLIC jim_engine_api jim_dsp)

# Its tests (docs/modules.md): built and run on the host and in the Blackfin simulator, as `jimos module test`.
jim_module_test(test_drive tests/test_drive.c LIBS jim_engine_drive jim_engine_gears jim_runtime jim_scenarios SHARDS_BFIN 2)
