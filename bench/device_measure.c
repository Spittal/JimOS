/* Device measurement core: see device_measure.h. Blackfin only (reads CYCLES). */
#include "device_measure.h"

#include "jim/dsp/osc_sine.h"
#include "jim/engines/sine.h"
#include "jim/engines/gears.h"
#include "jim/scenarios.h"

typedef struct measure_case {
    const jim_module *engine;
    const jim_scenario *scenario;
    uint32_t voices;
} measure_case;

/* Lightest first: if a heavy case misbehaves on the device, the light ones are already in. */
static const measure_case cases[JIM_MEASURE_CASES] = {
    { &jim_engine_sine, &jim_scenario_stress16, 16 },
    { &jim_engine_gears, &jim_scenario_held1, 1 },
    { &jim_engine_gears, &jim_scenario_held4, 4 },
    { &jim_engine_gears, &jim_scenario_held8, 8 },
    { &jim_engine_gears, &jim_scenario_stress16, 16 },
};

/* E12c: k1 and the library's schedule with the loop at 0 or 24 bytes past a 32-byte boundary. */
jim_phase bench_sine_mix_k1_a0(q31 *acc, jim_phase phase, uint32_t increment, q15 gain, unsigned shift,
                               uint32_t frames);
jim_phase bench_sine_mix_k1_a24(q31 *acc, jim_phase phase, uint32_t increment, q15 gain, unsigned shift,
                                uint32_t frames);
jim_phase bench_sine_mix_mix_a0(q31 *acc, jim_phase phase, uint32_t increment, q15 gain, unsigned shift,
                                uint32_t frames);
jim_phase bench_sine_mix_mix_a24(q31 *acc, jim_phase phase, uint32_t increment, q15 gain, unsigned shift,
                                 uint32_t frames);
extern char bench_sine_mix_k1_a0_loop[], bench_sine_mix_k1_a24_loop[];
extern char bench_sine_mix_mix_a0_loop[], bench_sine_mix_mix_a24_loop[];
const char *const jim_measure_kernel_names[JIM_MEASURE_KERNELS] = { "k1 a0", "k1 a24", "mix a0", "mix a24", "mul" };
void *const jim_measure_kernel_loops[JIM_MEASURE_KERNELS] = {
    bench_sine_mix_k1_a0_loop, bench_sine_mix_k1_a24_loop, bench_sine_mix_mix_a0_loop, bench_sine_mix_mix_a24_loop, 0,
};

#define ATTACK_END 64u
#define SUSTAIN_START 128u
#define SUSTAIN_END 328u

static inline uint32_t cycles(void)
{
    uint32_t value;
    __asm__ volatile("%0 = CYCLES;" : "=d"(value));
    return value;
}

static void phase_clear(jim_measure_phase *p)
{
    p->blocks = 0;
    p->sum_lo = 0;
    p->sum_hi = 0;
    p->min = 0xFFFFFFFFu;
    p->worst = 0;
}

static void phase_add(jim_measure_phase *p, uint32_t spent)
{
    uint32_t lo = p->sum_lo + spent;
    p->sum_hi += lo < spent;
    p->sum_lo = lo;
    p->blocks++;
    p->min = spent < p->min ? spent : p->min;
    p->worst = spent > p->worst ? spent : p->worst;
}

/* Mean of a phase; sums stay far below 2^32 * blocks, so divide the 64-bit sum by shifting through 32 bits. */
static uint32_t phase_mean(const jim_measure_phase *p)
{
    if (p->blocks == 0) {
        return 0;
    }
    /* sum_hi is 0 for every realistic case (200 blocks of < 21M cycles); saturate otherwise. */
    return p->sum_hi ? 0xFFFFFFFFu : p->sum_lo / p->blocks;
}

static uint32_t hash_block(uint32_t hash, const q31 *left, const q31 *right)
{
    for (uint32_t n = 0; n < JIM_MEASURE_BLOCK; n++) {
        uint32_t samples[2] = { (uint32_t)left[n], (uint32_t)right[n] };
        for (int c = 0; c < 2; c++) {
            for (int byte = 0; byte < 4; byte++) {
                hash ^= (samples[c] >> (8 * byte)) & 0xFFu;
                hash *= 16777619u;
            }
        }
    }
    return hash;
}

static uint32_t start_run(jim_measure *m)
{
    const measure_case *c = &cases[m->case_index];
    if (jim_runner_init(&m->a, c->engine, m->state_a, sizeof m->state_a, JIM_MEASURE_BLOCK,
                        c->scenario->events, c->scenario->event_count) != JIM_RUNNER_OK
        || jim_runner_init(&m->b, c->engine, m->state_b, sizeof m->state_b, JIM_MEASURE_BLOCK,
                           c->scenario->events, c->scenario->event_count) != JIM_RUNNER_OK) {
        m->error = m->case_index + 1u;
        return m->error;
    }
    m->block = 0;
    m->hash = 2166136261u;
    for (int i = 0; i < 2; i++) {
        phase_clear(&m->phase[i][0]);
        phase_clear(&m->phase[i][1]);
    }
    return 0;
}

uint32_t jim_measure_init(jim_measure *m)
{
    m->case_index = 0;
    m->run = 0;
    m->error = 0;
    for (uint32_t i = 0; i < JIM_MEASURE_CASES; i++) {
        jim_measure_result *r = &m->results[i];
        r->engine = cases[i].engine->name;
        r->scenario = cases[i].scenario->name;
        r->voices = cases[i].voices;
        r->first_attack_mean = r->first_sustain_mean = 0xFFFFFFFFu;
        r->second_attack_mean = r->second_sustain_mean = 0xFFFFFFFFu;
        r->first_sustain_min = r->second_sustain_min = 0xFFFFFFFFu;
        r->first_worst = r->second_worst = 0;
        r->hash = 0;
        r->mismatches = 0;
    }
    uint32_t overhead = 0xFFFFFFFFu;
    for (int i = 0; i < 16; i++) {
        uint32_t start = cycles();
        uint32_t spent = cycles() - start;
        overhead = spent < overhead ? spent : overhead;
    }
    m->overhead = overhead;
    m->kernel_index = 0;
    m->kernel_rep = 0;
    for (uint32_t k = 0; k < JIM_MEASURE_KERNELS; k++) {
        m->kernel_cold[k] = m->kernel_warm[k] = 0xFFFFFFFFu;
        m->kernel_hash[k] = 0;
    }
    m->kernel_mismatches = 0;
    return start_run(m);
}

static uint32_t min_u32(uint32_t a, uint32_t b)
{
    return a < b ? a : b;
}

static uint32_t max_u32(uint32_t a, uint32_t b)
{
    return a > b ? a : b;
}

static void finish_run(jim_measure *m)
{
    jim_measure_result *r = &m->results[m->case_index];
    if (m->run == 0) {
        r->hash = m->hash;
    }
    r->first_attack_mean = min_u32(r->first_attack_mean, phase_mean(&m->phase[0][0]));
    r->first_sustain_mean = min_u32(r->first_sustain_mean, phase_mean(&m->phase[0][1]));
    r->second_attack_mean = min_u32(r->second_attack_mean, phase_mean(&m->phase[1][0]));
    r->second_sustain_mean = min_u32(r->second_sustain_mean, phase_mean(&m->phase[1][1]));
    r->first_sustain_min = min_u32(r->first_sustain_min, m->phase[0][1].min);
    r->second_sustain_min = min_u32(r->second_sustain_min, m->phase[1][1].min);
    for (int p = 0; p < 2; p++) {
        r->first_worst = max_u32(r->first_worst, m->phase[0][p].worst);
        r->second_worst = max_u32(r->second_worst, m->phase[1][p].worst);
    }
}

static int blocks_equal(const jim_measure *m)
{
    uint32_t diff = 0;
    for (uint32_t n = 0; n < JIM_MEASURE_BLOCK; n++) {
        diff |= (uint32_t)(m->left_a[n] ^ m->left_b[n]) | (uint32_t)(m->right_a[n] ^ m->right_b[n]);
    }
    return diff == 0;
}

static void kernel_fill(q31 *buffer)
{
    for (uint32_t n = 0; n < JIM_MEASURE_KERNEL_FRAMES; n++) {
        buffer[n] = (q31)(n * 0x00123457u);
    }
}

static uint32_t kernel_hash(const q31 *buffer, jim_phase end)
{
    uint32_t hash = 2166136261u;
    for (uint32_t n = 0; n <= JIM_MEASURE_KERNEL_FRAMES; n++) {
        uint32_t word = n < JIM_MEASURE_KERNEL_FRAMES ? (uint32_t)buffer[n] : (uint32_t)end;
        hash = (hash ^ word) * 16777619u;
    }
    return hash;
}

/* One timed kernel call on a fresh buffer (filled untimed). Returns the cycles; *hash gets the output's. */
static uint32_t kernel_call(jim_measure *m, uint32_t k, uint32_t *hash)
{
    q31 *buffer = m->kernel_buffer;
    kernel_fill(buffer);
    const jim_phase phase = 0x12345678u;
    const uint32_t increment = 41000000u; /* about 421 Hz */
    const q15 gain = 20000;
    const unsigned shift = 4;
    jim_phase end = 0;
    uint32_t t0 = cycles();
    switch (k) {
    case 0:
        end = bench_sine_mix_k1_a0(buffer, phase, increment, gain, shift, JIM_MEASURE_KERNEL_FRAMES);
        break;
    case 1:
        end = bench_sine_mix_k1_a24(buffer, phase, increment, gain, shift, JIM_MEASURE_KERNEL_FRAMES);
        break;
    case 2:
        end = bench_sine_mix_mix_a0(buffer, phase, increment, gain, shift, JIM_MEASURE_KERNEL_FRAMES);
        break;
    case 3:
        end = bench_sine_mix_mix_a24(buffer, phase, increment, gain, shift, JIM_MEASURE_KERNEL_FRAMES);
        break;
    default:
        q31_mul_q15_block_bfin(buffer, buffer, gain, JIM_MEASURE_KERNEL_FRAMES);
        break;
    }
    uint32_t spent = cycles() - t0;
    *hash = kernel_hash(buffer, end);
    return spent;
}

/* One step: the kernel cold, then warm on the same input; best of JIM_MEASURE_KERNEL_REPS steps. */
static int kernel_step(jim_measure *m)
{
    const uint32_t k = m->kernel_index;
    uint32_t cold_hash, warm_hash;
    uint32_t cold = kernel_call(m, k, &cold_hash);
    uint32_t warm = kernel_call(m, k, &warm_hash);
    m->kernel_cold[k] = min_u32(m->kernel_cold[k], cold);
    m->kernel_warm[k] = min_u32(m->kernel_warm[k], warm);
    m->kernel_mismatches += cold_hash != warm_hash;
    if (m->kernel_rep == 0) {
        m->kernel_hash[k] = cold_hash;
    }
    if (++m->kernel_rep < JIM_MEASURE_KERNEL_REPS) {
        return 0;
    }
    m->kernel_rep = 0;
    return ++m->kernel_index >= JIM_MEASURE_KERNELS;
}

int jim_measure_step(jim_measure *m)
{
    if (m->error) {
        return 1;
    }
    if (m->case_index >= JIM_MEASURE_CASES) {
        return m->kernel_index >= JIM_MEASURE_KERNELS || kernel_step(m);
    }
    uint32_t t0 = cycles();
    jim_runner_render(&m->a, m->left_a, m->right_a, JIM_MEASURE_BLOCK);
    uint32_t t1 = cycles();
    jim_runner_render(&m->b, m->left_b, m->right_b, JIM_MEASURE_BLOCK);
    uint32_t t2 = cycles();

    int slot = m->block < ATTACK_END ? 0 : m->block >= SUSTAIN_START ? 1 : -1;
    if (slot >= 0) {
        phase_add(&m->phase[0][slot], t1 - t0);
        phase_add(&m->phase[1][slot], t2 - t1);
    }
    if (!blocks_equal(m)) {
        m->results[m->case_index].mismatches++;
    }
    if (m->run == 0) {
        m->hash = hash_block(m->hash, m->left_a, m->right_a);
    }

    if (++m->block < SUSTAIN_END) {
        return 0;
    }
    finish_run(m);
    if (++m->run < JIM_MEASURE_RUNS) {
        start_run(m);
        return 0;
    }
    m->run = 0;
    if (++m->case_index < JIM_MEASURE_CASES) {
        start_run(m);
    }
    return 0; /* the kernels follow the last case */
}

uint32_t jim_measure_done(const jim_measure *m)
{
    return m->case_index < JIM_MEASURE_CASES ? m->case_index
                                             : JIM_MEASURE_CASES + (m->kernel_index >= JIM_MEASURE_KERNELS);
}
