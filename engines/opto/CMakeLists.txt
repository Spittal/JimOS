# Opto (E19x-optofilter): a leveling compressor after the optical kind, for buses. Kind JIM_MODULE_EFFECT; its page is
# the UI kit's blocks under a picture of the amplifier's front panel (jim_ui).
add_library(jim_engine_opto STATIC opto.c)
target_include_directories(jim_engine_opto PUBLIC include)
target_link_libraries(jim_engine_opto PUBLIC jim_engine_api jim_dsp jim_ui)
