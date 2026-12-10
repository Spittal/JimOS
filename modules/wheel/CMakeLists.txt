# wheel (E313): the example and the test fixture of the midi service (ADR 0020; docs/modules.md, "The services"): a
# page on mixer mode's T2 showing a MIDI keyboard's mod wheel as it arrives over USB, and sending a controller and a
# note out. Not in the default set: `jimos module install modules/wheel` puts it on a unit, shift + T2 chooses it.
add_library(jim_engine_wheel STATIC wheel.c)
target_include_directories(jim_engine_wheel PUBLIC include)
target_link_libraries(jim_engine_wheel PUBLIC jim_engine_api jim_dsp jim_gfx)

jim_module_test(test_wheel tests/test_wheel.c LIBS jim_engine_wheel)
