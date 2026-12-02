/*
 * Cycle benchmark for the FFTs (jim/dsp/fft.h), in the Blackfin simulator: what an analyser or a spectral module pays
 * per transform. Simulator cycles are an instruction-level estimate with no cache, SDRAM or stall model
 * (docs/architecture.md, "What simulator cycle counts mean").
 */
#include "jim/dsp/fft.h"
#include "jim/platform/sim.h"

static jim_complex buffer[1024];

static void line(const char *what, unsigned bits, uint32_t cycles)
{
    jim_sim_puts(what);
    jim_sim_puts(" ");
    jim_sim_put_u32(1u << bits);
    jim_sim_puts(" | cycles ");
    jim_sim_put_u32(cycles);
    jim_sim_puts(" | us at 400 MHz ");
    jim_sim_put_u32(cycles / 400u);
    jim_sim_puts("\n");
}

static void fill(uint32_t samples)
{
    uint32_t seed = 1u;
    q31 *s = (q31 *)buffer;
    for (uint32_t i = 0; i < samples; i++) {
        seed = seed * 1664525u + 1013904223u;
        s[i] = (q31)seed >> 2;
    }
}

int main(void)
{
    jim_sim_puts("fft (simulator estimate)\n");
    for (unsigned bits = 9; bits <= 11; bits++) {
        fill(1u << bits);
        uint32_t start = jim_cycles();
        jim_fft_hann((q31 *)buffer, bits);
        line("hann window", bits, jim_cycles() - start);
        start = jim_cycles();
        jim_fft_real(buffer, bits);
        line("real fft", bits, jim_cycles() - start);
        start = jim_cycles();
        int32_t sum = 0;
        for (uint32_t k = 1; k < (1u << (bits - 1u)); k++) {
            sum += jim_fft_db(buffer[k]);
        }
        line("dB of every bin", bits, jim_cycles() - start);
        (void)sum;
    }
    fill(2048);
    uint32_t start = jim_cycles();
    jim_fft(buffer, 10);
    line("complex fft", 10, jim_cycles() - start);
    start = jim_cycles();
    jim_ifft(buffer, 10);
    line("complex ifft", 10, jim_cycles() - start);
    return 0;
}
