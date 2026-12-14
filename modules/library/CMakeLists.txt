# The sample library's input module (ADR 0009, docs/further-reading/plans/m5-sampler.md step 3): browses samples/*.wav through
# config->samples and plays the chosen one into the input channel. It draws its own screen (the UI kit).
add_library(jim_engine_library STATIC library.c)
target_include_directories(jim_engine_library PUBLIC include)
target_link_libraries(jim_engine_library PUBLIC jim_engine_api jim_dsp jim_ui)

# Its tests (docs/modules.md): built and run on the host and in the Blackfin simulator, as `jimos module test`.
jim_module_test(test_library tests/test_library.c LIBS jim_engine_library jim_ui)
