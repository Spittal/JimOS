# The EQ (M4.3's second effect): six fixed bands, +-12 dB each, and a dry/wet mix. Kind JIM_MODULE_EFFECT.
add_library(jim_engine_eq STATIC eq.c)
target_include_directories(jim_engine_eq PUBLIC include)
target_link_libraries(jim_engine_eq PUBLIC jim_engine_api jim_dsp)
