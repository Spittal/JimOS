# The recorder (m5-mix.md, ADR 0009): one recording of the master, after its effects, played back over it.
# Kind JIM_MODULE_RECORDER; it draws its own screen (the UI kit).
add_library(jim_engine_recorder STATIC recorder.c)
target_include_directories(jim_engine_recorder PUBLIC include)
target_link_libraries(jim_engine_recorder PUBLIC jim_engine_api jim_dsp jim_ui)

# Its tests (docs/modules.md): built and run on the host and in the Blackfin simulator, as `jimos module test`.
jim_module_test(test_recorder tests/test_recorder.c LIBS jim_engine_recorder jim_ui)
