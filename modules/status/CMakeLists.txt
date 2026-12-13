add_library(jim_engine_status STATIC status.c)
target_include_directories(jim_engine_status PUBLIC include)
target_link_libraries(jim_engine_status PUBLIC jim_engine_api jim_gfx jim_ui)
jim_module_test(test_status tests/test_status.c LIBS jim_engine_status jim_ui jim_gfx)
