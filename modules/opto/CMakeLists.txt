# Opto (E192): a leveling compressor after the optical kind, for buses. Kind JIM_MODULE_EFFECT; its page is
# the UI kit's blocks under a picture of the amplifier's front panel (jim_ui).
add_library(jim_engine_opto STATIC opto.c)
target_include_directories(jim_engine_opto PUBLIC include)
target_link_libraries(jim_engine_opto PUBLIC jim_engine_api jim_dsp jim_ui)

# Its tests (docs/modules.md): built and run on the host and in the Blackfin simulator, as `jimos module test`.
jim_module_test(test_opto tests/test_opto.c LIBS jim_engine_opto jim_engine_gears jim_runtime jim_scenarios SHARDS_BFIN 2)
