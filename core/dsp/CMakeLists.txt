add_library(jim_dsp STATIC src/osc_sine.c src/osc_blep.c src/svf.c src/fft.c src/fft_tables.c src/tables.c
            src/pitch.c src/voice.c src/voice_tables.c)
target_include_directories(jim_dsp PUBLIC include PRIVATE src)

# Blackfin fast paths: each is proven bit-exact against its portable
# definition by the tests, in the simulator (see jim/dsp/fixed.h).
if(CMAKE_SYSTEM_PROCESSOR STREQUAL "bfin")
    target_sources(jim_dsp PRIVATE src/bfin/sine_mix.S src/bfin/q31_mul_q15_block.S
                   src/bfin/umulsi3_highpart.c) # what -Os code calls and libgcc lacks
endif()
