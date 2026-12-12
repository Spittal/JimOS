# The follower (E356): a modulator, an envelope follower on the levels service (capability "levels"). The module is the
# envelope and the picture over its blocks; the core routes its offset to the target.
add_library(jim_engine_follower STATIC follower.c)
target_include_directories(jim_engine_follower PUBLIC include)
target_link_libraries(jim_engine_follower PUBLIC jim_engine_api jim_dsp jim_gfx jim_ui)

# Its tests (docs/modules.md): built and run on the host and in the Blackfin simulator, as `jimos module test`.
# DEVICE_CHECK: under two seconds in the Blackfin simulator, so it runs beside the core's own in `scripts/check.sh
# --device` (cmake/jim_module.cmake).
jim_module_test(test_follower tests/test_follower.c LIBS jim_engine_follower jim_ui jim_gfx DEVICE_CHECK)
