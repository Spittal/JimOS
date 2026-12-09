# FWFFT: a spectral effect (JIM_MODULE_EFFECT): overlap-added short-time Fourier transforms (jim/dsp/fft.h), its bins
# smeared, frozen, shifted, scrambled, gated and crushed; its rings and bins in bulk; its picture stacked spectrum lines.
add_library(jim_engine_fwfft STATIC fwfft.c)
target_include_directories(jim_engine_fwfft PUBLIC include)
target_link_libraries(jim_engine_fwfft PUBLIC jim_engine_api jim_dsp jim_ui)
