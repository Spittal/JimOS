# beat (docs/modules.md): in a JimOS tree's modules/beat/, built and tested with the rest. Outside one, the SDK
# builds it without this file: jimos module build DIR (or the SDK's bin/jimos-module build DIR).
add_library(jim_engine_beat STATIC beat.c)
target_include_directories(jim_engine_beat PUBLIC include)
target_link_libraries(jim_engine_beat PUBLIC jim_engine_api jim_dsp jim_gfx jim_ui)

jim_module_test(test_beat tests/test_beat.c LIBS jim_engine_beat jim_ui jim_gfx)
