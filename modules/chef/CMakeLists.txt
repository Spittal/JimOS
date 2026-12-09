# Chef: a four-band saturator, each band driven into its own warm clipper on its encoder (four pans on the stove).
# Kind JIM_MODULE_EFFECT.
add_library(jim_engine_chef STATIC chef.c)
target_include_directories(jim_engine_chef PUBLIC include)
target_link_libraries(jim_engine_chef PUBLIC jim_engine_api jim_dsp jim_ui)

# Its tests (docs/modules.md): built and run on the host and in the Blackfin simulator, as `jimos module test`.
jim_module_test(test_chef tests/test_chef.c LIBS jim_engine_chef jim_engine_gears jim_runtime jim_scenarios SHARDS_BFIN 3)
