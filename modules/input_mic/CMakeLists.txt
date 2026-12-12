# The mic (E212): an input module hearing the built-in mic, passed through; its page a scope and its gain.
add_library(jim_engine_input_mic STATIC input_mic.c)
target_include_directories(jim_engine_input_mic PUBLIC include)
target_link_libraries(jim_engine_input_mic PUBLIC jim_engine_api jim_dsp jim_ui)

# Its tests (docs/modules.md): built and run on the host and in the Blackfin simulator, as `jimos module test`.
jim_module_test(test_input_mic tests/test_input_mic.c LIBS jim_engine_input_mic jim_ui)
