# Twin (E344): two pattern sequencers played together from the keyboard's halves, a note effect (JIM_MODULE_NOTE). Its
# page is the UI kit's blocks under its picture (visual, show).
add_library(jim_engine_twin STATIC twin.c)
target_include_directories(jim_engine_twin PUBLIC include)
target_link_libraries(jim_engine_twin PUBLIC jim_engine_api jim_dsp jim_gfx jim_ui)

# Its tests (docs/modules.md): built and run on the host and in the Blackfin simulator, as `jimos module test`. The
# note runner (tests/support/note_runner.h) drives it with the core's clock (the module host's: jim_module_host).
jim_module_test(test_twin tests/test_twin.c LIBS jim_engine_twin jim_module_host)
