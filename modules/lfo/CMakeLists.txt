# The LFO (M5, docs/plans/m5-effects.md): a modulator (ABI 6, JIM_MODULE_MODULATOR). The host routes its offset to a
# parameter (its routing is the Platform lane's); the module is the oscillator and the picture over its blocks.
add_library(jim_engine_lfo STATIC lfo.c)
target_include_directories(jim_engine_lfo PUBLIC include)
target_link_libraries(jim_engine_lfo PUBLIC jim_engine_api jim_dsp jim_ui)
