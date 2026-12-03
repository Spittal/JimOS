# The metronome (M5, docs/plans/m5-time.md): the clock slot's module (JIM_MODULE_CLOCK, ABI 6): the tempo, tap tempo,
# the meter and the click. It draws its own page.
add_library(jim_engine_metronome STATIC metronome.c)
target_include_directories(jim_engine_metronome PUBLIC include)
target_link_libraries(jim_engine_metronome PUBLIC jim_engine_api jim_dsp jim_ui)
