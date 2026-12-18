# The master (issue #84): an input module hearing what the unit plays, passed through; its page a scope.
add_library(jim_engine_input_master STATIC input_master.c)
target_include_directories(jim_engine_input_master PUBLIC include)
target_link_libraries(jim_engine_input_master PUBLIC jim_engine_api jim_dsp jim_ui)

# Its tests (docs/modules.md): built and run on the host and in the Blackfin simulator, as `jimos module test`.
jim_module_test(test_input_master tests/test_input_master.c LIBS jim_engine_input_master jim_ui)
