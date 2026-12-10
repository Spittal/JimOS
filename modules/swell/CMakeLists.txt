# swell (E296): the example of a second synth play style (ADR 0020, section 3; docs/modules.md, "The envelope's
# curve"): an envelope that is not an ADSR, made as a curve and asked of the play-style service. Not in the default
# set: `jimos module install modules/swell` puts it on a unit, shift + T2 chooses it.
add_library(jim_engine_swell STATIC swell.c)
target_include_directories(jim_engine_swell PUBLIC include)
target_link_libraries(jim_engine_swell PUBLIC jim_engine_api jim_dsp jim_gfx)

jim_module_test(test_swell tests/test_swell.c LIBS jim_engine_swell)
