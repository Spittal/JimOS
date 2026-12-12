# volume (E345): a utility effect, gain, balance, stereo width and polarity. Kind JIM_MODULE_EFFECT; its page is the UI
# kit's blocks under a picture (visual).
add_library(jim_engine_volume STATIC volume.c)
target_include_directories(jim_engine_volume PUBLIC include)
target_link_libraries(jim_engine_volume PUBLIC jim_engine_api jim_dsp jim_gfx jim_ui)

# Its tests (docs/modules.md): built and run on the host and in the Blackfin simulator, as `jimos module test`.
# DEVICE_CHECK: under two seconds in the Blackfin simulator, so it runs beside the core's own in `scripts/check.sh
# --device` (cmake/jim_module.cmake).
jim_module_test(test_volume tests/test_volume.c LIBS jim_engine_volume jim_ui jim_gfx DEVICE_CHECK)
