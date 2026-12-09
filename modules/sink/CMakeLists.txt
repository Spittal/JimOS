add_library(jim_engine_sink STATIC sink.c screen.c)
target_include_directories(jim_engine_sink PUBLIC include)
target_link_libraries(jim_engine_sink PUBLIC jim_engine_api jim_dsp jim_gfx jim_ui)

# Its tests (docs/modules.md): built and run on the host and in the Blackfin simulator, as `jimos module test`.
jim_module_test(test_engine_sink tests/test_engine_sink.c LIBS jim_engine_sink jim_runtime jim_scenarios SHARDS_BFIN 2)
