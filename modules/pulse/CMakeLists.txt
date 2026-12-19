# The sync pulse out (issue #74), an effect (JIM_MODULE_EFFECT): a pulse on the left while the transport runs, the
# sound in mono on the right. Its page is the UI kit's blocks under its picture (visual, show).
add_library(jim_engine_pulse STATIC pulse.c)
target_include_directories(jim_engine_pulse PUBLIC include)
target_link_libraries(jim_engine_pulse PUBLIC jim_engine_api jim_dsp jim_gfx jim_ui)

# Its tests (docs/modules.md): driven by the core's clock (the module host's clock alone: jim_module_host).
jim_module_test(test_pulse tests/test_pulse.c LIBS jim_engine_pulse jim_module_host)
