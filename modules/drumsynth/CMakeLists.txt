# The drum (E98): a drum synth, a kit of 24 keys with eight controls each. A synth-kind module for the drum slot;
# it draws its own screen (the UI kit).
add_library(jim_engine_drumsynth STATIC drumsynth.c)
target_include_directories(jim_engine_drumsynth PUBLIC include)
target_link_libraries(jim_engine_drumsynth PUBLIC jim_engine_api jim_dsp jim_ui)
