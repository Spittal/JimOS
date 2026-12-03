# The drum sampler (M5, docs/plans/m5-sampler.md): one recording, each of the 24 drum keys playing its own part. A
# synth-kind module for the drum slot that hears the input (JIM_FLAG_INPUT); it draws its own screen (the UI kit).
add_library(jim_engine_drumsampler STATIC drumsampler.c)
target_include_directories(jim_engine_drumsampler PUBLIC include)
target_link_libraries(jim_engine_drumsampler PUBLIC jim_engine_api jim_dsp jim_ui)
