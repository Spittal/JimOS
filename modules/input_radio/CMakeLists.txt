# The FM radio (E212): an input module hearing the FM receiver, passed through; tuning, seeking and its gain, asked of
# the core (ADR 0012); its page a scope, the signal and the gain.
add_library(jim_engine_input_radio STATIC input_radio.c)
target_include_directories(jim_engine_input_radio PUBLIC include)
target_link_libraries(jim_engine_input_radio PUBLIC jim_engine_api jim_dsp jim_ui)

# Its tests (docs/modules.md): built and run on the host and in the Blackfin simulator, as `jimos module test`.
jim_module_test(test_input_radio tests/test_input_radio.c LIBS jim_engine_input_radio jim_ui)
