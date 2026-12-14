# The drum sampler (M5, docs/further-reading/plans/m5-sampler.md): one recording, each of the 24 drum keys playing its own part. A
# drum-kind module for the drum slot that hears the input (the capability "input"); it draws its own screen (the UI kit).
add_library(jim_engine_drumsampler STATIC drumsampler.c)
target_include_directories(jim_engine_drumsampler PUBLIC include)
target_link_libraries(jim_engine_drumsampler PUBLIC jim_engine_api jim_dsp jim_ui)

# Its tests (docs/modules.md): built and run on the host and in the Blackfin simulator, as `jimos module test`.
jim_module_test(test_drumsampler tests/test_drumsampler.c LIBS jim_engine_drumsampler jim_ui)
# The channel's dynamic envelope in it (E163): the settings it follows, bit for bit.
jim_module_test(test_drumsampler_env tests/test_drumsampler_env.c LIBS jim_engine_drumsampler jim_ui)
