add_executable(jimos-render render_main.c wav.c)
target_link_libraries(jimos-render PRIVATE jim_engine_sine jim_runtime jim_scenarios)
