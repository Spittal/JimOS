# The sampler (M5, docs/further-reading/plans/m5-sampler.md): one recording played across the keyboard. A synth-kind module that hears
# the input (the capability "input") and records into its bulk memory; it draws its own screen (the UI kit).
add_library(jim_engine_sampler STATIC sampler.c)
target_include_directories(jim_engine_sampler PUBLIC include)
target_link_libraries(jim_engine_sampler PUBLIC jim_engine_api jim_dsp jim_ui)

# Its tests (docs/modules.md): built and run on the host and in the Blackfin simulator, as `jimos module test`.
jim_module_test(test_sampler tests/test_sampler.c LIBS jim_engine_sampler jim_ui)
