/*
 * Cycle benchmark: every instrument's worst case by its settings (E401). Eight notes held as bench_instruments.c,
 * then one setting at a time at each end (a choice: each of its values), every setting at 0, every setting at its
 * top, and the chord two octaves down and up; the others as the core sends a fresh module's. A line a case:
 *   sweep | NAME | CASE | block mean M worst W | cpu/1000 N
 * and a last line an instrument naming its worst. What it is for: isolation stops a module whose call of 64 frames
 * passes 400,000 cycles (jim/isolate.h), 689 per mille here, and module code on the unit runs 1.1 to 1.25 times
 * these counts (E398): a case over about 550 can be stopped on the unit. Simulator cycles: an instruction-level
 * estimate with no cache, SDRAM or stall model (docs/architecture.md, "What simulator cycle counts mean").
 */
#include "jim/engines/belt.h"
#include "jim/engines/bricks.h"
#include "jim/engines/collage.h"
#include "jim/engines/fabric.h"
#include "jim/engines/gears.h"
#include "jim/engines/hottub.h"
#include "jim/engines/sampler.h"
#include "jim/engines/sink.h"
#include "jim/engines/toad.h"
#include "jim/expression_host.h"
#include "jim/platform/sim.h"

#define BLOCK 32u
#define BUDGET_PER_BLOCK 290249u /* 400 MHz x 32 / 44100 */

static uint64_t state[4096 / 8];
static uint64_t bulk[(1100u * 1024u) / 8u]; /* the largest bulk_size of them: belt's and the sampler's, about 1 MB */
static q31 left[BLOCK], right[BLOCK];

/* An initial value as the core sends it to a fresh module (core/os/src/audio.c: starting_values, send_values,
 * jim_audio_value_q15): on a whole shown step (0 .. 100), a choice on its own value. Not the declared number: the
 * middle, 16384, arrives as 16383, and an engine with a quicker path for one exact value may never take it (E399). */
static q15 core_value(const jim_module *m, unsigned p)
{
    const int shown = (m->params[p].initial * 100 + Q15_MAX / 2) / Q15_MAX * 10; /* 0 .. 1000, a step of 10 */
    unsigned n = 0;
    while (m->choices[p] && m->choices[p][n]) {
        n++;
    }
    if (n >= 2u) {
        const int i = (shown * (int)(n - 1u) + 500) / 1000;
        return (q15)(i * Q15_MAX / (int)(n - 1u));
    }
    return (q15)(shown * Q15_MAX / 1000);
}

static uint32_t run(const jim_module *m, int one, q15 one_value, int all, int shift, uint32_t *worst_out)
{
    for (uint32_t i = 0; i < sizeof state / sizeof state[0]; i++) {
        state[i] = 0;
    }
    static jim_expression_host style;
    jim_expression_host_init_for(&style, m->kind);
    jim_module_config config = { .max_frames = BLOCK, .bulk = m->bulk_size ? bulk : 0, .bulk_bytes = m->bulk_size,
                                 .expression = &style.service };
    m->init(state, &config);
    for (unsigned p = 0; p < JIM_PARAM_COUNT; p++) {
        if (m->params[p].name && !(m->endless & (1u << p))) {
            const q15 v = (int)p == one ? one_value : all < 0 ? core_value(m, p) : (q15)all;
            const jim_event e = { .type = JIM_EVENT_PARAM, .param = (uint8_t)p, .value = v };
            m->handle_event(state, &e);
        }
    }
    static const uint8_t chord[8] = { 48, 52, 55, 60, 64, 67, 71, 72 };
    for (unsigned k = 0; k < 8u; k++) {
        const jim_event e = { .type = JIM_EVENT_NOTE_ON, .note = (uint8_t)(chord[k] + shift), .velocity = 100 };
        m->handle_event(state, &e);
    }
    for (unsigned b = 0; b < 48u; b++) {
        m->process(state, 0, 0, left, right, BLOCK);
    }
    uint32_t total = 0, worst = 0;
    for (unsigned b = 0; b < 48u; b++) {
        const uint32_t t0 = jim_cycles();
        m->process(state, 0, 0, left, right, BLOCK);
        const uint32_t spent = jim_cycles() - t0;
        total += spent;
        worst = spent > worst ? spent : worst;
    }
    *worst_out = worst;
    return total / 48u;
}

static uint32_t top_mean;
static const char *top_what;
static int top_value;

static void line(const jim_module *m, const char *what, int value, uint32_t mean, uint32_t worst)
{
    jim_sim_puts("sweep | ");
    jim_sim_puts(m->name);
    jim_sim_puts(" | ");
    jim_sim_puts(what);
    if (value >= 0) {
        jim_sim_puts(" ");
        jim_sim_put_u32((uint32_t)value);
    }
    jim_sim_puts(" | block mean ");
    jim_sim_put_u32(mean);
    jim_sim_puts(" worst ");
    jim_sim_put_u32(worst);
    jim_sim_puts(" | cpu/1000 ");
    jim_sim_put_u32(mean * 1000u / BUDGET_PER_BLOCK);
    jim_sim_puts("\n");
    if (mean > top_mean) {
        top_mean = mean;
        top_what = what;
        top_value = value;
    }
}

static void sweep(const jim_module *m)
{
    if (m->state_size > sizeof state || m->bulk_size > sizeof bulk) {
        jim_sim_puts(m->name);
        jim_sim_puts(": no room\n");
        return;
    }
    uint32_t worst;
    top_mean = 0;
    uint32_t mean = run(m, -1, 0, -1, 0, &worst);
    line(m, "initial", -1, mean, worst);
    for (unsigned p = 0; p < JIM_PARAM_COUNT; p++) {
        if (!m->params[p].name || (m->endless & (1u << p))) {
            continue;
        }
        unsigned n = 0;
        while (m->choices[p] && m->choices[p][n]) {
            n++;
        }
        const unsigned cases = n >= 2u ? n : 2u;
        for (unsigned c = 0; c < cases; c++) {
            const q15 v = (q15)(c * (unsigned)Q15_MAX / (cases - 1u));
            mean = run(m, (int)p, v, -1, 0, &worst);
            line(m, m->params[p].name, v, mean, worst);
        }
    }
    mean = run(m, -1, 0, 0, 0, &worst);
    line(m, "every setting", 0, mean, worst);
    mean = run(m, -1, 0, Q15_MAX, 0, &worst);
    line(m, "every setting", Q15_MAX, mean, worst);
    mean = run(m, -1, 0, -1, -24, &worst);
    line(m, "two octaves down", -1, mean, worst);
    mean = run(m, -1, 0, -1, 24, &worst);
    line(m, "two octaves up", -1, mean, worst);
    const uint32_t per_mille = top_mean * 1000u / BUDGET_PER_BLOCK;
    jim_sim_puts("sweep worst | ");
    jim_sim_puts(m->name);
    jim_sim_puts(" | ");
    jim_sim_puts(top_what);
    if (top_value >= 0) {
        jim_sim_puts(" ");
        jim_sim_put_u32((uint32_t)top_value);
    }
    jim_sim_puts(" | cpu/1000 ");
    jim_sim_put_u32(per_mille);
    jim_sim_puts("\n");
}

int main(void)
{
    static const jim_module *const instruments[] = { &jim_engine_gears,  &jim_engine_sink,
                                                     &jim_engine_hottub, &jim_engine_bricks, &jim_engine_belt,
                                                     &jim_engine_toad,   &jim_engine_collage, &jim_engine_fabric,
                                                     &jim_engine_sampler };
    for (unsigned i = 0; i < sizeof instruments / sizeof instruments[0]; i++) {
        sweep(instruments[i]);
    }
    return 0;
}
