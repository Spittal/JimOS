add_executable(jimos-render render_main.c wav.c)
target_link_libraries(jimos-render PRIVATE jim_engine_sine jim_engine_sub jim_engine_sub_blep4 jim_runtime
                      jim_scenarios)

add_executable(jimos-osc-probe osc_probe.c wav.c)
target_link_libraries(jimos-osc-probe PRIVATE jim_dsp)
