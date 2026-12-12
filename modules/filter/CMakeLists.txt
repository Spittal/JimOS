# Filter (E192): a multimode state-variable filter with drive and an envelope follower. Kind
# JIM_MODULE_EFFECT; its page is the UI kit's blocks under its response curve, drawn live (jim_ui).
add_library(jim_engine_filter STATIC filter.c)
target_include_directories(jim_engine_filter PUBLIC include)
target_link_libraries(jim_engine_filter PUBLIC jim_engine_api jim_dsp jim_ui)

# Its tests (docs/modules.md): built and run on the host and in the Blackfin simulator, as `jimos module test`.
jim_module_test(test_filter tests/test_filter.c LIBS jim_engine_filter jim_engine_gears jim_runtime jim_scenarios SHARDS_BFIN 2)
