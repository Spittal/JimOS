jim_add_sim_executable(bench_engine bench_engine.c)
target_link_libraries(bench_engine PRIVATE jim_engine_gears
                      jim_runtime jim_scenarios)
add_test(NAME bench_engine COMMAND bench_engine)
set_tests_properties(bench_engine PROPERTIES LABELS bench)

# Effect modules (M4.3): one block through the effect alone; see bench_effect.c.
jim_add_sim_executable(bench_effect bench_effect.c)
target_link_libraries(bench_effect PRIVATE jim_engine_drive jim_engine_eq jim_engine_delay jim_engine_reverb jim_engine_lfo)
target_link_libraries(bench_effect PRIVATE jim_engine_opto jim_engine_filter) # E192
target_link_libraries(bench_effect PRIVATE jim_engine_fwfft jim_engine_moon) # the spectral effect, the tape echo
target_link_libraries(bench_effect PRIVATE jim_engine_chef jim_engine_halo) # the band drive, the long reverb
target_link_libraries(bench_effect PRIVATE jim_engine_input_mic jim_engine_input_radio) # E212: the inputs
target_link_libraries(bench_effect PRIVATE jim_engine_volume) # E345: the utility effect
add_test(NAME bench_effect COMMAND bench_effect)
set_tests_properties(bench_effect PROPERTIES LABELS bench)

# The mixer (m5-mix.md): eight tracks and the live sound into stereo; see bench_mixer.c.
jim_add_sim_executable(bench_mixer bench_mixer.c)
target_link_libraries(bench_mixer PRIVATE jim_engine_mixer)
add_test(NAME bench_mixer COMMAND bench_mixer)
set_tests_properties(bench_mixer PROPERTIES LABELS bench)

# The tape (tape.md): eight tracks stopped, playing, recording, counting in, running down; see bench_tape.c.
jim_add_sim_executable(bench_tape bench_tape.c)
target_link_libraries(bench_tape PRIVATE jim_engine_tape)
add_test(NAME bench_tape COMMAND bench_tape)
set_tests_properties(bench_tape PROPERTIES LABELS bench)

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
target_link_libraries(bench_device_mirror PRIVATE jim_engine_gears
                      jim_runtime jim_scenarios)
add_test(NAME bench_device_mirror COMMAND bench_device_mirror)
set_tests_properties(bench_device_mirror PROPERTIES LABELS bench)

# The core's audio path (ADR 0008): the slot graph around near-free modules, one and two channels; see bench_os_audio.c.
jim_add_sim_executable(bench_os_audio bench_os_audio.c ${PROJECT_SOURCE_DIR}/tests/support/hal_store_none.c)
target_link_libraries(bench_os_audio PRIVATE jim_os)
add_test(NAME bench_os_audio COMMAND bench_os_audio)
set_tests_properties(bench_os_audio PROPERTIES LABELS bench)
# The same with every module isolated behind ops that call directly (E374): the core's glue around an isolated call.
jim_add_sim_executable(bench_os_audio_isolated bench_os_audio.c ${PROJECT_SOURCE_DIR}/tests/support/hal_store_none.c)
target_compile_definitions(bench_os_audio_isolated PRIVATE BENCH_ISOLATED=1)
target_link_libraries(bench_os_audio_isolated PRIVATE jim_os)
add_test(NAME bench_os_audio_isolated COMMAND bench_os_audio_isolated)
set_tests_properties(bench_os_audio_isolated PROPERTIES LABELS bench)

# The shell's frame drawn in strips as on the unit (E151); see bench_os_draw.c.
jim_add_sim_executable(bench_os_draw bench_os_draw.c ${PROJECT_SOURCE_DIR}/tests/support/hal_store_none.c)
target_link_libraries(bench_os_draw PRIVATE jim_os jim_engine_gears gcc) # libgcc last: the shell divides
add_test(NAME bench_os_draw COMMAND bench_os_draw)
set_tests_properties(bench_os_draw PROPERTIES LABELS bench)

# The audio interrupt's output loop (platform/op1/src/audio_out.h) alone: the volume and the two meters (E388).
jim_add_sim_executable(bench_audio_out bench_audio_out.c)
target_include_directories(bench_audio_out PRIVATE ${PROJECT_SOURCE_DIR}/platform/op1/include)
target_link_libraries(bench_audio_out PRIVATE jim_dsp)
add_test(NAME bench_audio_out COMMAND bench_audio_out)
set_tests_properties(bench_audio_out PROPERTIES LABELS bench)

# The unit's memcpy and memset (platform/op1/src/mem.c) alone, compiled as the unit's images compile them (E375).
jim_add_sim_executable(bench_mem bench_mem.c)
target_compile_options(bench_mem PRIVATE -O2 -fno-tree-loop-distribute-patterns)
target_link_libraries(bench_mem PRIVATE jim_dsp)
add_test(NAME bench_mem COMMAND bench_mem)
set_tests_properties(bench_mem PROPERTIES LABELS bench)

# The shared voice (jim/dsp/voice.h): its tick, pitch and note-on alone; see bench_voice.c.
jim_add_sim_executable(bench_voice bench_voice.c)
target_link_libraries(bench_voice PRIVATE jim_dsp)
add_test(NAME bench_voice COMMAND bench_voice)
set_tests_properties(bench_voice PROPERTIES LABELS bench)

# The samplers (M5): the sample reader alone, then each engine idle, recording, and with 1, 4 and 8 voices; see
# bench_sampler.c.
jim_add_sim_executable(bench_sampler bench_sampler.c)
target_link_libraries(bench_sampler PRIVATE jim_engine_sampler jim_engine_drumsampler jim_dsp)
add_test(NAME bench_sampler COMMAND bench_sampler)
set_tests_properties(bench_sampler PROPERTIES LABELS bench)

# The Time lane (M5): the core's clock, endless's, the arpeggiator's, twin's, the chord's and the key's notes(), the metronome;
# see bench_time.c.
jim_add_sim_executable(bench_time bench_time.c)
target_link_libraries(bench_time PRIVATE jim_os jim_engine_endless jim_engine_arp jim_engine_twin jim_engine_chord jim_engine_key jim_engine_metronome gcc) # libgcc last: the main loop divides
add_test(NAME bench_time COMMAND bench_time)
set_tests_properties(bench_time PROPERTIES LABELS bench)

# Paths (jim/path.h, E165): strokes, circles, discs and a gear, whole and in 8 strips through a list; see bench_path.c.
jim_add_sim_executable(bench_path bench_path.c)
target_link_libraries(bench_path PRIVATE jim_gfx)
add_test(NAME bench_path COMMAND bench_path)
set_tests_properties(bench_path PROPERTIES LABELS bench)

# Gears' still picture, every part showing (E168); see bench_gears_screen.c.
jim_add_sim_executable(bench_gears_screen bench_gears_screen.c)
target_link_libraries(bench_gears_screen PRIVATE jim_engine_gears jim_gfx gcc)
add_test(NAME bench_gears_screen COMMAND bench_gears_screen)
set_tests_properties(bench_gears_screen PROPERTIES LABELS bench)
# The stack's screen (ADR 0015): every tower still, and one falling; see bench_stack_screen.c.
jim_add_sim_executable(bench_stack_screen bench_stack_screen.c)
target_link_libraries(bench_stack_screen PRIVATE jim_engine_stack jim_gfx jim_ui gcc)
add_test(NAME bench_stack_screen COMMAND bench_stack_screen)
set_tests_properties(bench_stack_screen PROPERTIES LABELS bench)

# A frame in the unit's 8 strips against the same frame drawn whole (docs/plans/display.md, E160); see
# bench_os_frame.c.
jim_add_sim_executable(bench_os_frame bench_os_frame.c ${PROJECT_SOURCE_DIR}/tests/support/hal_store_none.c)
target_link_libraries(bench_os_frame PRIVATE jim_os jim_engine_gears jim_engine_drumsynth jim_engine_tape jim_engine_fwfft
                      jim_engine_mixer gcc) # libgcc last: the shell divides
add_test(NAME bench_os_frame COMMAND bench_os_frame)
set_tests_properties(bench_os_frame PROPERTIES LABELS bench)

# Sink and Hot Tub, with Gears beside them for comparison; see bench_sink_hottub.c.
jim_add_sim_executable(bench_sink_hottub bench_sink_hottub.c)
target_link_libraries(bench_sink_hottub PRIVATE jim_engine_sink jim_engine_hottub jim_engine_gears jim_runtime jim_scenarios)
add_test(NAME bench_sink_hottub COMMAND bench_sink_hottub)
set_tests_properties(bench_sink_hottub PROPERTIES LABELS bench)

# Sink's and Hot Tub's screens, every part showing; see bench_sink_hottub_screen.c.
jim_add_sim_executable(bench_sink_hottub_screen bench_sink_hottub_screen.c)
target_link_libraries(bench_sink_hottub_screen PRIVATE jim_engine_sink jim_engine_hottub jim_engine_toad jim_gfx gcc)
add_test(NAME bench_sink_hottub_screen COMMAND bench_sink_hottub_screen)
set_tests_properties(bench_sink_hottub_screen PROPERTIES LABELS bench)
# Bricks (FM): every stacking with 4 and 8 voices beside Gears' held4 and held8, and its screen; see bench_bricks.c.
jim_add_sim_executable(bench_bricks bench_bricks.c)
target_link_libraries(bench_bricks PRIVATE jim_engine_bricks jim_engine_gears jim_runtime jim_scenarios jim_gfx gcc)
add_test(NAME bench_bricks COMMAND bench_bricks)
set_tests_properties(bench_bricks PROPERTIES LABELS bench)

# Every instrument on the shared voice, eight notes held, the same way (E326); see bench_instruments.c.
jim_add_sim_executable(bench_instruments bench_instruments.c)
target_link_libraries(bench_instruments PRIVATE jim_engine_gears jim_engine_sink jim_engine_hottub
                      jim_engine_bricks jim_engine_belt jim_engine_toad jim_engine_collage jim_engine_fabric
                      jim_engine_sampler gcc)
add_test(NAME bench_instruments COMMAND bench_instruments)
set_tests_properties(bench_instruments PROPERTIES LABELS bench)

# Every instrument's worst case by its settings: one at a time at each end, all at once, the chord low and high (E401).
jim_add_sim_executable(bench_instruments_sweep bench_instruments_sweep.c)
target_link_libraries(bench_instruments_sweep PRIVATE jim_engine_gears jim_engine_sink jim_engine_hottub
                      jim_engine_bricks jim_engine_belt jim_engine_toad jim_engine_collage jim_engine_fabric
                      jim_engine_sampler gcc)
add_test(NAME bench_instruments_sweep COMMAND bench_instruments_sweep)
set_tests_properties(bench_instruments_sweep PROPERTIES LABELS bench)
