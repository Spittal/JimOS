# The LFO (M5, docs/further-reading/plans/m5-effects.md): a modulator (JIM_MODULE_MODULATOR). The core routes its offset to a
# parameter; the module is the oscillator and the picture over its blocks.
add_library(jim_engine_lfo STATIC lfo.c)
target_include_directories(jim_engine_lfo PUBLIC include)
target_link_libraries(jim_engine_lfo PUBLIC jim_engine_api jim_dsp jim_ui)

# Its tests (docs/modules.md): built and run on the host and in the Blackfin simulator, as `jimos module test`.
jim_module_test(test_lfo tests/test_lfo.c LIBS jim_engine_lfo)
