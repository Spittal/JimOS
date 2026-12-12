# The FFTs (jim/dsp/fft.h): one transform at each size; see bench_fft.c.
jim_add_sim_executable(bench_fft bench_fft.c)
target_link_libraries(bench_fft PRIVATE jim_dsp)
add_test(NAME bench_fft COMMAND bench_fft)
set_tests_properties(bench_fft PROPERTIES LABELS bench)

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

# Paths (jim/path.h, E165): strokes, circles, discs and a gear, whole and in 8 strips through a list; see bench_path.c.
jim_add_sim_executable(bench_path bench_path.c)
target_link_libraries(bench_path PRIVATE jim_gfx)
add_test(NAME bench_path COMMAND bench_path)
set_tests_properties(bench_path PROPERTIES LABELS bench)

# A frame in the unit's 8 strips against the same frame drawn whole (docs/plans/display.md, E160); see
# bench_os_frame.c.
jim_add_sim_executable(bench_os_frame bench_os_frame.c ${PROJECT_SOURCE_DIR}/tests/support/hal_store_none.c)
target_link_libraries(bench_os_frame PRIVATE jim_os jim_engine_gears jim_engine_drumsynth jim_engine_tape jim_engine_fwfft
                      jim_engine_mixer gcc) # libgcc last: the shell divides
add_test(NAME bench_os_frame COMMAND bench_os_frame)
set_tests_properties(bench_os_frame PROPERTIES LABELS bench)
# The core's clock (core/os/src/clock.c): publish and advance a chunk; see bench_clock.c.
jim_add_sim_executable(bench_clock bench_clock.c)
target_link_libraries(bench_clock PRIVATE jim_os gcc)
add_test(NAME bench_clock COMMAND bench_clock)
set_tests_properties(bench_clock PROPERTIES LABELS bench)

# Any module's cost as the unit runs it (E403): its .jmod loaded into the core, isolated, put where its kind goes and
# swept through its settings; see module_bench.c. Not a test: `jimos module bench DIR|FILE.jmod` writes the module
# file into module-bench/module_bench_file.h (tools/mkjmod.py cfile), builds this and runs it. Until then the header
# holds no file and the program says so.
set(JIM_MODULE_BENCH_FILE ${CMAKE_CURRENT_BINARY_DIR}/module-bench/module_bench_file.h)
if(NOT EXISTS ${JIM_MODULE_BENCH_FILE})
    file(WRITE ${JIM_MODULE_BENCH_FILE} "/* none yet: jimos module bench DIR */\n"
         "static const unsigned char jim_bench_jmod[1] = { 0 };\n"
         "static const unsigned jim_bench_jmod_bytes = 0u;\n")
endif()
jim_add_sim_executable(jimos-module-bench module_bench.c ${PROJECT_SOURCE_DIR}/tests/support/hal_store_none.c)
target_include_directories(jimos-module-bench PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/module-bench)
target_link_libraries(jimos-module-bench PRIVATE jim_os jim_exports gcc) # libgcc last: the shell divides
