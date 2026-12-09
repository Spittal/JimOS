# Halo: a lush, long reverb, an eight-line modulated feedback delay network with a shimmer (the tail an octave up, fed
# back). Kind JIM_MODULE_EFFECT.
add_library(jim_engine_halo STATIC halo.c)
target_include_directories(jim_engine_halo PUBLIC include)
target_link_libraries(jim_engine_halo PUBLIC jim_engine_api jim_dsp jim_ui)

# Its tests (docs/modules.md): built and run on the host and in the Blackfin simulator, as `jimos module test`.
jim_module_test(test_halo tests/test_halo.c LIBS jim_engine_halo jim_engine_gears jim_runtime jim_scenarios SHARDS_BFIN 9)
