# The arpeggiator (M5, docs/plans/m5-time.md): a note effect (JIM_MODULE_NOTE, ABI 6). It draws its own page.
add_library(jim_engine_arp STATIC arp.c)
target_include_directories(jim_engine_arp PUBLIC include)
target_link_libraries(jim_engine_arp PUBLIC jim_engine_api jim_dsp jim_ui)
