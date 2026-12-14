# The arpeggiator (M5, docs/further-reading/plans/m5-time.md): a note effect (JIM_MODULE_NOTE). It draws its own page.
add_library(jim_engine_arp STATIC arp.c)
target_include_directories(jim_engine_arp PUBLIC include)
target_link_libraries(jim_engine_arp PUBLIC jim_engine_api jim_dsp jim_ui)

# Its tests (docs/modules.md): built and run on the host and in the Blackfin simulator, as `jimos module test`.
jim_module_test(test_arp tests/test_arp.c LIBS jim_engine_arp jim_module_host)
