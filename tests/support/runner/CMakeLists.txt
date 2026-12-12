# The pre-OS engine runner and its scenarios: test support. One module driven through a timeline of events without
# the core, for the module tests' golden renders, jimos-render (platform/host) and the unit's hello image.
add_library(jim_runtime STATIC runner.c)
target_include_directories(jim_runtime PUBLIC include)
target_link_libraries(jim_runtime PUBLIC jim_engine_api)
add_library(jim_scenarios STATIC scenarios.c)
target_include_directories(jim_scenarios PUBLIC include)
target_link_libraries(jim_scenarios PUBLIC jim_engine_api)
