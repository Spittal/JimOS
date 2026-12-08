# Filter (E19x-optofilter): a multimode state-variable filter with drive and an envelope follower. Kind
# JIM_MODULE_EFFECT; its page is the UI kit's blocks under its response curve, drawn live (jim_ui).
add_library(jim_engine_filter STATIC filter.c)
target_include_directories(jim_engine_filter PUBLIC include)
target_link_libraries(jim_engine_filter PUBLIC jim_engine_api jim_dsp jim_ui)
