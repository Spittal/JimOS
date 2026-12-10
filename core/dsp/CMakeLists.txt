add_library(jim_dsp STATIC src/osc_sine.c src/osc_blep.c src/svf.c src/fft.c src/fft_tables.c src/tables.c
            src/voice.c src/curve.c src/voice_tables.c src/sample.c src/groove.c src/drum_env.c)
target_include_directories(jim_dsp PUBLIC include PRIVATE src)
# The shared voice's note handling runs once a note, not once a sample: at -O2 it takes 1.1 KB of L1 code, against
# 7 KB at -O3 (which unrolls its loops over the eight voices) and 0.6 KB at -Os (a note-on 1,070 cycles, against 1,460
# at -Os; bench_voice). Its per-tick part is inline in voice.h, compiled with its engine.
set_source_files_properties(src/voice.c PROPERTIES COMPILE_OPTIONS -O2)

# Blackfin fast paths: each is proven bit-exact against its portable
# definition by the tests, in the simulator (see jim/dsp/fixed.h).
if(CMAKE_SYSTEM_PROCESSOR STREQUAL "bfin")
    target_sources(jim_dsp PRIVATE src/bfin/sine_mix.S src/bfin/q31_mul_q15_block.S src/bfin/fft_pass.S
                   src/bfin/umulsi3_highpart.c) # what -Os code calls and libgcc lacks
endif()
