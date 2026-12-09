# The reverb (M5, docs/plans/m5-effects.md): a four-line feedback delay network, rooms to halls. Kind
# JIM_MODULE_EFFECT; its lines in bulk memory (SDRAM on the unit), read and written in bursts (jim/dsp/ring.h).
add_library(jim_engine_reverb STATIC reverb.c)
target_include_directories(jim_engine_reverb PUBLIC include)
target_link_libraries(jim_engine_reverb PUBLIC jim_engine_api jim_dsp)
