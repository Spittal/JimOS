/*
 * The audio interrupt's output loop (platform/op1/src/audio_out.h, E388), alone, in the Blackfin simulator: one
 * 128-frame block, the size the unit renders, scaled by the volume knob's gain into the DMA's ring with the two
 * meters taken (the master's peak and the level the LEDs show). With the knob at rest (every block but a few) and
 * while it turns (the gain ramps across the block). Compiled -O3, as audio_op1.c is.
 *
 * Simulator cycles are an instruction-level estimate with no cache, SDRAM or stall model (docs/architecture.md,
 * "What simulator cycle counts mean").
 */
#include <stdint.h>

#include "jim/platform/sim.h"

#include "../platform/op1/src/audio_out.h"

#define BLOCK JIM_OP1_AUDIO_HALF
#define BLOCKS 64u

static q31 left[BLOCK], right[BLOCK];
static uint32_t ring[2u * BLOCK];
static uint32_t peak, heard;

__attribute__((noinline)) static void block(int32_t from, int32_t to)
{
    jim_op1_audio_out(ring, left, right, from, to, &peak, &heard);
}

static void (*volatile render)(int32_t, int32_t) = block; /* through a pointer: never folded into the loop below */

static void report(const char *what, uint32_t cycles)
{
    const uint32_t mean = (cycles + BLOCKS / 2u) / BLOCKS, tenths = (mean * 10u + BLOCK / 2u) / BLOCK;
    jim_sim_puts("audio out | ");
    jim_sim_puts(what);
    jim_sim_puts(" | block mean ");
    jim_sim_put_u32(mean);
    jim_sim_puts(" | cycles/frame ");
    jim_sim_put_u32(tenths / 10u);
    jim_sim_puts(".");
    jim_sim_put_u32(tenths % 10u);
    jim_sim_puts("\n");
}

int main(void)
{
    for (uint32_t n = 0; n < BLOCK; n++) {
        left[n] = (q31)(n * 0x00400000u) - 0x10000000; /* both signs, rising: the peak moves every frame */
        right[n] = -left[n];
    }
    uint32_t start = jim_cycles();
    for (uint32_t b = 0; b < BLOCKS; b++) {
        render(20000, 20000);
    }
    report("the volume at rest", jim_cycles() - start);
    start = jim_cycles();
    for (uint32_t b = 0; b < BLOCKS; b++) {
        render((int32_t)(b * 256u), (int32_t)(b * 256u + 256u));
    }
    report("the volume turning", jim_cycles() - start);
    return (int)(ring[0] & 0u);
}
