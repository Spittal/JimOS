add_library(jim_engine_clock STATIC clock.c)
target_include_directories(jim_engine_clock PUBLIC include)
target_link_libraries(jim_engine_clock PUBLIC jim_engine_api jim_gfx jim_ui)
# test_clock is the song clock's (tests/test_clock.c): this page's test has its own name.
# DEVICE_CHECK: under two seconds in the Blackfin simulator, so it runs beside the core's own in `scripts/check.sh
# --device` (cmake/jim_module.cmake).
jim_module_test(test_clock_page tests/test_clock_page.c LIBS jim_engine_clock jim_ui jim_gfx DEVICE_CHECK)
