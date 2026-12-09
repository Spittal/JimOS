add_library(jim_engine_toad STATIC toad.c screen.c)
target_include_directories(jim_engine_toad PUBLIC include)
target_link_libraries(jim_engine_toad PUBLIC jim_engine_api jim_dsp jim_gfx jim_ui)

# Its tests (docs/modules.md): built and run on the host and in the Blackfin simulator, as `jimos module test`.
jim_module_test(test_engine_toad tests/test_engine_toad.c LIBS jim_engine_toad jim_runtime jim_scenarios SHARDS_BFIN 2)
