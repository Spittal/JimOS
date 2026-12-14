# Value (from the follower, E356): a modulator moved by a value from the unit: a level (the levels and output
# services), an envelope the notes play, a note, the tilt (motion), the volume knob (output) or USB MIDI (midi). The
# module is the follower and the picture over its blocks; the core routes its offset to the target.
add_library(jim_engine_value STATIC value.c)
target_include_directories(jim_engine_value PUBLIC include)
target_link_libraries(jim_engine_value PUBLIC jim_engine_api jim_dsp jim_gfx jim_ui)

# Its tests (docs/modules.md): built and run on the host and in the Blackfin simulator, as `jimos module test`.
jim_module_test(test_value tests/test_value.c LIBS jim_engine_value jim_ui jim_gfx)
