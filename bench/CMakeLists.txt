jim_add_sim_executable(bench_engine bench_engine.c)
target_link_libraries(bench_engine PRIVATE jim_engine_sine jim_engine_sub jim_engine_sub_mono
                      jim_engine_sub_blep4
                      jim_runtime jim_scenarios)
add_test(NAME bench_engine COMMAND bench_engine)
set_tests_properties(bench_engine PROPERTIES LABELS bench)

# Effect modules (M4.3): one block through the effect alone; see bench_effect.c.
jim_add_sim_executable(bench_effect bench_effect.c)
target_link_libraries(bench_effect PRIVATE jim_engine_drive jim_engine_eq)
add_test(NAME bench_effect COMMAND bench_effect)
set_tests_properties(bench_effect PROPERTIES LABELS bench)

# The mixer (m5-mix.md): eight tracks and the live sound into stereo; see bench_mixer.c.
jim_add_sim_executable(bench_mixer bench_mixer.c)
target_link_libraries(bench_mixer PRIVATE jim_engine_mixer)
add_test(NAME bench_mixer COMMAND bench_mixer)
set_tests_properties(bench_mixer PROPERTIES LABELS bench)

# The recorder (m5-mix.md): a block of the master recorded, and played back over it; see bench_recorder.c.
jim_add_sim_executable(bench_recorder bench_recorder.c)
target_link_libraries(bench_recorder PRIVATE jim_engine_recorder)
add_test(NAME bench_recorder COMMAND bench_recorder)
set_tests_properties(bench_recorder PROPERTIES LABELS bench)

# The FFTs (jim/dsp/fft.h): one transform at each size; see bench_fft.c.
jim_add_sim_executable(bench_fft bench_fft.c)
target_link_libraries(bench_fft PRIVATE jim_dsp)
add_test(NAME bench_fft COMMAND bench_fft)
set_tests_properties(bench_fft PROPERTIES LABELS bench)

# The drum (E98): blocks with 1, 4 and 8 voices ringing; see bench_drumsynth.c.
jim_add_sim_executable(bench_drumsynth bench_drumsynth.c)
target_link_libraries(bench_drumsynth PRIVATE jim_engine_drumsynth)
add_test(NAME bench_drumsynth COMMAND bench_drumsynth)
set_tests_properties(bench_drumsynth PROPERTIES LABELS bench)

# Display prototype (E9): drawing kernel costs; see bench_gfx.c.
jim_add_sim_executable(bench_gfx bench_gfx.c)
add_test(NAME bench_gfx COMMAND bench_gfx)
set_tests_properties(bench_gfx PROPERTIES LABELS bench)

# M1.6 device measurement, simulator half: the same core the Opus 2 plugin runs.
jim_add_sim_executable(bench_device_mirror bench_device_mirror.c device_measure.c sine_mix_variants.S)
target_link_libraries(bench_device_mirror PRIVATE jim_engine_sine jim_engine_sub
                      jim_runtime jim_scenarios)
add_test(NAME bench_device_mirror COMMAND bench_device_mirror)
set_tests_properties(bench_device_mirror PROPERTIES LABELS bench)

# The core's audio path (ADR 0008): the slot graph around near-free modules, one and two channels; see bench_os_audio.c.
jim_add_sim_executable(bench_os_audio bench_os_audio.c ${PROJECT_SOURCE_DIR}/tests/support/hal_store_none.c)
target_link_libraries(bench_os_audio PRIVATE jim_os)
add_test(NAME bench_os_audio COMMAND bench_os_audio)
set_tests_properties(bench_os_audio PROPERTIES LABELS bench)
