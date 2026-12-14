# Endless (M5, docs/further-reading/plans/m5-time.md): the OP-1's quick step sequencer, a note effect (JIM_MODULE_NOTE). It
# draws its own page (the UI kit).
add_library(jim_engine_endless STATIC endless.c)
target_include_directories(jim_engine_endless PUBLIC include)
target_link_libraries(jim_engine_endless PUBLIC jim_engine_api jim_dsp jim_ui)

# Its tests (docs/modules.md): built and run on the host and in the Blackfin simulator, as `jimos module test`.
jim_module_test(test_endless tests/test_endless.c LIBS jim_engine_endless jim_module_host SHARDS_BFIN 2)
