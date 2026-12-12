# The drum (E98): a drum synth, a kit of 24 keys with eight controls each. A synth-kind module for the drum slot;
# it draws its own screen (the UI kit).
add_library(jim_engine_drumsynth STATIC drumsynth.c)
target_include_directories(jim_engine_drumsynth PUBLIC include)
target_link_libraries(jim_engine_drumsynth PUBLIC jim_engine_api jim_dsp jim_ui)

# Its tests (docs/modules.md): built and run on the host and in the Blackfin simulator, as `jimos module test`.
jim_module_test(test_drumsynth tests/test_drumsynth.c LIBS jim_engine_drumsynth jim_runtime jim_ui SHARDS_BFIN 2)
# The channel's dynamic envelope in it (E163): the settings it follows, bit for bit.
jim_module_test(test_drumsynth_env tests/test_drumsynth_env.c LIBS jim_engine_drumsynth jim_ui)
