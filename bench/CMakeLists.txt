# The core's cycle benchmarks: programs run in the Blackfin simulator by `jimos check --device`, their lines kept
# by tools/check_device.py and read by `jimos perf sim` (tools/perf.py: a line's first fields are its key). The core's
# only (E404): a module's cost is `jimos module bench`, below.
#
#   jim_bench(NAME [SOURCE file.c] [LIBS ...] [SOURCES more...] [DEFINITIONS ...] [OPTIONS ...] [INCLUDES ...])
#
# makes bench_NAME from bench_NAME.c (or SOURCE) and adds it as a test with the label `bench`.
function(jim_bench name)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "SOURCE" "LIBS;SOURCES;DEFINITIONS;OPTIONS;INCLUDES")
    if(NOT arg_SOURCE)
        set(arg_SOURCE bench_${name}.c)
    endif()
    jim_add_sim_executable(bench_${name} ${arg_SOURCE} ${arg_SOURCES})
    target_link_libraries(bench_${name} PRIVATE ${arg_LIBS})
    target_compile_definitions(bench_${name} PRIVATE ${arg_DEFINITIONS})
    target_compile_options(bench_${name} PRIVATE ${arg_OPTIONS})
    target_include_directories(bench_${name} PRIVATE ${arg_INCLUDES})
    add_test(NAME bench_${name} COMMAND bench_${name})
    set_tests_properties(bench_${name} PROPERTIES LABELS bench)
endfunction()

set(no_store ${PROJECT_SOURCE_DIR}/tests/support/hal_none.c) # a HAL with no storage, for a bench of the core

jim_bench(voice LIBS jim_dsp) # the shared voice (jim/dsp/voice.h): its tick, pitch and note-on alone
jim_bench(fft LIBS jim_dsp)   # the FFTs (jim/dsp/fft.h): one transform at each size
# the unit's memcpy and memset (platform/op1/src/mem.c) alone, compiled as the unit's images compile them (E375)
jim_bench(mem LIBS jim_dsp OPTIONS -O2 -fno-tree-loop-distribute-patterns)
# the audio interrupt's output loop (platform/op1/src/audio_out.h) alone: the volume and the two meters (E388)
jim_bench(audio_out LIBS jim_dsp INCLUDES ${PROJECT_SOURCE_DIR}/platform/op1/include)
jim_bench(path LIBS jim_gfx)  # paths (jim/path.h, E165): strokes, circles, discs, a gear, whole and in 8 strips
jim_bench(clock LIBS jim_os gcc) # the core's clock (core/os/src/clock.c): publish and advance a chunk
# the core's audio path (ADR 0008): the slot graph around near-free modules, one and two channels
jim_bench(os_audio LIBS jim_os SOURCES ${no_store})
# the same with every module isolated behind ops that call directly (E374): the core's glue around an isolated call
jim_bench(os_audio_isolated SOURCE bench_os_audio.c LIBS jim_os SOURCES ${no_store} DEFINITIONS BENCH_ISOLATED=1)
# a page's frame as the unit draws it, against the same frame drawn whole (docs/further-reading/plans/display.md), on the core's test
# modules' pages (tests/modules); libgcc last: the shell divides
jim_bench(os_frame SOURCES ${no_store}
          LIBS jim_os jim_test_tone jim_test_hit jim_test_reel jim_test_gain jim_test_desk gcc)

# Any module's cost as the unit runs it (E404): its .jmod loaded into the core, isolated, put where its kind goes and
# swept through its settings; see module_bench.c. Not a test: `jimos module bench DIR|FILE.jmod` writes the module
# file into module-bench/module_bench_file.h (tools/mkjmod.py cfile), builds this and runs it. Until then the header
# holds no file and the program says so.
set(JIM_MODULE_BENCH_FILE ${CMAKE_CURRENT_BINARY_DIR}/module-bench/module_bench_file.h)
if(NOT EXISTS ${JIM_MODULE_BENCH_FILE})
    file(WRITE ${JIM_MODULE_BENCH_FILE} "/* none yet: jimos module bench DIR */\n"
         "static const unsigned char jim_bench_jmod[1] = { 0 };\n"
         "static const unsigned jim_bench_jmod_bytes = 0u;\n")
endif()
jim_add_sim_executable(jimos-module-bench module_bench.c ${no_store})
target_include_directories(jimos-module-bench PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/module-bench)
target_link_libraries(jimos-module-bench PRIVATE jim_module_place jim_os jim_exports gcc) # libgcc last: the shell divides
