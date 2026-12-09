add_library(jim_engine_sine STATIC sine.c)
target_include_directories(jim_engine_sine PUBLIC include)
target_link_libraries(jim_engine_sine PUBLIC jim_engine_api jim_dsp)

# Its tests (docs/modules.md): built and run on the host and in the Blackfin simulator, as `jimos module test`.
jim_module_test(test_engine_sine tests/test_engine_sine.c LIBS jim_engine_sine jim_runtime jim_scenarios SHARDS_BFIN 2)
