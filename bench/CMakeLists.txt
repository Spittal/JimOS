jim_add_sim_executable(bench_engine bench_engine.c)
target_link_libraries(bench_engine PRIVATE jim_engine_sine jim_engine_sub jim_engine_sub_mono
                      jim_runtime jim_scenarios)
add_test(NAME bench_engine COMMAND bench_engine)
set_tests_properties(bench_engine PROPERTIES LABELS bench)

# Display prototype (E9): drawing kernel costs; see bench_gfx.c.
jim_add_sim_executable(bench_gfx bench_gfx.c)
add_test(NAME bench_gfx COMMAND bench_gfx)
set_tests_properties(bench_gfx PROPERTIES LABELS bench)

