# The key: a note effect (JIM_MODULE_NOTE). Its page is the kit's blocks, its picture an octave of keys.
add_library(jim_engine_key STATIC key.c)
target_include_directories(jim_engine_key PUBLIC include)
target_link_libraries(jim_engine_key PUBLIC jim_engine_api jim_dsp jim_gfx jim_ui)

# Its tests (docs/modules.md): built and run on the host and in the Blackfin simulator, as `jimos module test`.
jim_module_test(test_key tests/test_key.c LIBS jim_engine_key jim_ui jim_gfx)
