# The drum channel's play-style page (ADR 0020, section 3; E283): T2 in drum mode (JIM_MODULE_DRUM_PLAY_STYLE): the
# dynamic envelope. It draws its own page and makes no sound.
add_library(jim_engine_drumstyle STATIC drumstyle.c)
target_include_directories(jim_engine_drumstyle PUBLIC include)
target_link_libraries(jim_engine_drumstyle PUBLIC jim_engine_api jim_dsp jim_gfx jim_ui)

# Its tests (docs/modules.md): built and run on the host and in the Blackfin simulator, as `jimos module test`.
jim_module_test(test_drumstyle tests/test_drumstyle.c LIBS jim_engine_drumstyle jim_ui)
