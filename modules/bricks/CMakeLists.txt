add_library(jim_engine_bricks STATIC bricks.c screen.c)
target_include_directories(jim_engine_bricks PUBLIC include)
target_link_libraries(jim_engine_bricks PUBLIC jim_engine_api jim_dsp jim_gfx jim_ui)

# Its tests (docs/modules.md): built and run on the host and in the Blackfin simulator, as `jimos module test`.
jim_module_test(test_bricks tests/test_bricks.c LIBS jim_engine_bricks jim_runtime jim_scenarios SHARDS_BFIN 4)
