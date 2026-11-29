add_library(jim_runtime STATIC src/runner.c)
target_include_directories(jim_runtime PUBLIC include)
target_link_libraries(jim_runtime PUBLIC jim_engine_api)
