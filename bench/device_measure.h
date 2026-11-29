/*
 * Device measurement core (M1.6): the same engine work, timed the same way,
 * in the Blackfin simulator (bench_device_mirror) and on an OP-1 inside an
 * Opus 2 plugin (local/opus-measure, not in the repository). Comparing the
 * two block by block gives the hardware-to-simulator ratio for this code.
 *
 * Each step renders one 32-frame block twice, through two runners whose
 * state is identical:
 *   first   runner A: whatever the caches hold when the step starts (on the
 *           device, inside TE's audio interrupt: the OS ran in between)
 *   second  runner B, straight after, the same work: code and data warm
 * Their outputs must be equal (checked every block), and A's output over
 * the first run is hashed, so the device proves it computed exactly what
 * the simulator did. Each case runs JIM_MEASURE_RUNS times; per phase
 * (as bench_engine: attack blocks 0-63, sustain 128-327) the best run's
 * mean and the smallest single block are kept, which filters out the
 * interrupts that land inside a timed block on the device.
 *
 * After the engines, single kernels (E12): each version of the sine mix
 * kernel and the block multiply, timed alone on JIM_MEASURE_KERNEL_FRAMES
 * frames, best of JIM_MEASURE_KERNEL_REPS calls; the sine versions must
 * produce identical output.
 *
 * The caller places the struct (on the device: L1 data memory, where the
 * simulator's flat timing is closest to the truth) and calls step once per
 * audio block until it returns 1.
 */
#ifndef JIM_BENCH_DEVICE_MEASURE_H
#define JIM_BENCH_DEVICE_MEASURE_H

#include <stdint.h>

#include "jim/runtime/runner.h"

#define JIM_MEASURE_BLOCK 32u
#define JIM_MEASURE_RUNS 4u
#define JIM_MEASURE_CASES 5u
#define JIM_MEASURE_STATE_BYTES 2048u
#define JIM_MEASURE_KERNELS 4u
#define JIM_MEASURE_KERNEL_FRAMES 256u
#define JIM_MEASURE_KERNEL_REPS 8u

typedef struct jim_measure_phase {
    uint32_t blocks;
    uint32_t sum_lo, sum_hi; /* two words: no 64-bit arithmetic on the device path */
    uint32_t min, worst;
} jim_measure_phase;

typedef struct jim_measure_result {
    const char *engine;
    const char *scenario;
    uint32_t voices;
    /* Best run's mean per block, smallest and largest single block over all runs. */
    uint32_t first_attack_mean, first_sustain_mean, second_attack_mean, second_sustain_mean;
    uint32_t first_sustain_min, second_sustain_min;
    uint32_t first_worst, second_worst;
    uint32_t hash;       /* FNV-1a of runner A's output, first run */
    uint32_t mismatches; /* blocks where A and B differed (must be 0) */
} jim_measure_result;

typedef struct jim_measure {
    /* Working state: keep it together so one fast-memory allocation holds it. */
    uint64_t state_a[JIM_MEASURE_STATE_BYTES / 8];
    uint64_t state_b[JIM_MEASURE_STATE_BYTES / 8];
    q31 left_a[JIM_MEASURE_BLOCK], right_a[JIM_MEASURE_BLOCK];
    q31 left_b[JIM_MEASURE_BLOCK], right_b[JIM_MEASURE_BLOCK];
    jim_runner a, b;
    uint32_t case_index, run, block;
    uint32_t hash;
    jim_measure_phase phase[2][2]; /* [first/second][attack/sustain], this run */
    uint32_t overhead;             /* smallest empty timed interval */
    uint32_t error;                /* non-zero: setup failed (case index + 1) */
    jim_measure_result results[JIM_MEASURE_CASES];
    /* Kernels: k0, k1 (bench/sine_mix_variants.S), the library's sine mix, the block multiply. */
    q31 kernel_buffer[JIM_MEASURE_KERNEL_FRAMES];
    uint32_t kernel_index, kernel_rep;
    uint32_t kernel_min[JIM_MEASURE_KERNELS];
    uint32_t kernel_hash[JIM_MEASURE_KERNELS];
} jim_measure;

extern const char *const jim_measure_kernel_names[JIM_MEASURE_KERNELS];

/* Sets up the first case. Returns 0, or non-zero if an engine refused. */
uint32_t jim_measure_init(jim_measure *m);

/* One timed block pair. Returns 1 once every case and run is done. */
int jim_measure_step(jim_measure *m);

/* Cases finished so far (results[0..n-1] are final); kernels count as one more. */
uint32_t jim_measure_done(const jim_measure *m);

#endif
