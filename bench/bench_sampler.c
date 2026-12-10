/*
 * Cycle benchmark for the sample reader and the two samplers (M5, docs/plans/m5-sampler.md), in the Blackfin simulator:
 * 32-frame blocks. The reader alone (one head, unity speed and a fifth up), then each engine idle, recording, and with
 * 1, 4 and 8 voices sounding. Simulator cycles are an instruction-level estimate with no cache, SDRAM or stall model
 * (docs/architecture.md, "What simulator cycle counts mean"): on the unit the samples are in SDRAM, uncached, and each
 * voice's two reads a frame cost more (the tape's streams: about 17 per mille each, E87).
 */
#include "jim/play_style_host.h"
#include "jim/dsp/osc_sine.h"
#include "jim/dsp/sample.h"
#include "jim/engines/drumsampler.h"
#include "jim/engines/sampler.h"
#include "jim/platform/sim.h"

#define BLOCK 32u
#define BLOCKS 100u
#define BUDGET_PER_BLOCK 290249u /* 400 MHz x 32 / 44100 */

static uint64_t state[256];
static uint64_t bulk[(JIM_DRUMSAMPLER_CAPACITY * 2u + 8192u) / 8u];
static q31 input[BLOCK], left[BLOCK], right[BLOCK];
static int shaped; /* E163: T2's dynamic envelope shaped (not flat), for the drum sampler */

static void report(const char *module, const char *label, unsigned voices, uint32_t total, uint32_t worst)
{
    const uint32_t mean = total / BLOCKS;
    jim_sim_puts(module);
    jim_sim_puts(" | ");
    jim_sim_puts(label);
    jim_sim_puts(" | block mean ");
    jim_sim_put_u32(mean);
    jim_sim_puts(" worst ");
    jim_sim_put_u32(worst);
    jim_sim_puts(" | cycles/sample/voice ");
    jim_sim_put_u32(mean / BLOCK / (voices ? voices : 1u));
    jim_sim_puts(" | cpu/1000 ");
    jim_sim_put_u32(mean * 1000u / BUDGET_PER_BLOCK);
    jim_sim_puts("\n");
}

static void bench_reader(const char *label, int32_t cents)
{
    int16_t *data = (int16_t *)bulk;
    for (uint32_t n = 0; n < 20000u; n++) {
        data[n] = (int16_t)(n * 2654435761u >> 16);
    }
    jim_sample_head head = { 0, 0, 0, 0, 0x40000000, 0 };
    jim_sample_step(&head, cents);
    uint32_t total = 0, worst = 0;
    for (unsigned b = 0; b < BLOCKS; b++) {
        const uint32_t start = jim_cycles();
        jim_sample_mix(&head, data, 19000, left, BLOCK);
        const uint32_t spent = jim_cycles() - start;
        total += spent;
        worst = spent > worst ? spent : worst;
    }
    report("sample reader", label, 1, total, worst);
}

static void process(const jim_module *m, const q31 *in)
{
    m->process(state, in, in, left, right, BLOCK);
}

static void event(const jim_module *m, uint8_t type, uint8_t note, uint8_t param, q15 value)
{
    const jim_event e = { .type = type, .note = note, .velocity = 100, .param = param, .value = value };
    m->handle_event(state, &e);
}

/* A fresh module with 2 s recorded from a sine (through its sampling page), then `count` notes, measured. */
static void bench_engine(const jim_module *m, const char *name, const char *label, const uint8_t *notes, unsigned count,
                         int measure_recording, int loop)
{
    for (uint32_t i = 0; i < sizeof state / sizeof state[0]; i++) {
        state[i] = 0;
    }
    static jim_play_style_host style; /* E283: the channel's play style, as the core keeps it */
    jim_play_style_host_init_for(&style, m->kind);
    jim_module_config config = { .max_frames = BLOCK, .bulk = bulk, .bulk_bytes = m->bulk_size,
                                 .play_style = &style.service };
    m->init(state, &config);
    for (uint8_t p = 0; shaped && p < 4u; p++) { /* attack 20 %, middle 75 %, release 10 %, region 30 */
        static const q15 shape[4] = { 6553, 24575, 3276, 9830 };
        jim_play_style_host_set(&style, p, shape[p]);
    }
    event(m, JIM_EVENT_TAP, 0, 3, 0); /* the sampling page */
    event(m, JIM_EVENT_NOTE_ON, 40, 0, 0);
    jim_phase phase = 0;
    uint32_t total = 0, worst = 0;
    for (unsigned b = 0; b < 2756u; b++) { /* 2 s */
        for (uint32_t n = 0; n < BLOCK; n++) {
            input[n] = jim_sine_at(phase) >> 1;
            phase += 42852281u; /* 440 Hz */
        }
        const uint32_t start = jim_cycles();
        process(m, input);
        const uint32_t spent = jim_cycles() - start;
        if (b < BLOCKS) {
            total += spent;
            worst = spent > worst ? spent : worst;
        }
    }
    event(m, JIM_EVENT_NOTE_OFF, 40, 0, 0);
    if (measure_recording) {
        report(name, "recording", 0, total, worst);
    }
    if (loop) {
        event(m, JIM_EVENT_PARAM, 0, JIM_SAMPLER_LOOP, Q15_MAX / 2);
    }
    for (unsigned k = 0; k < count; k++) {
        event(m, JIM_EVENT_NOTE_ON, notes[k], 0, 0);
        if (loop < 0) { /* the drum sampler: this key loops */
            event(m, JIM_EVENT_TURN, 0, JIM_DRUMSAMPLER_MODE, 2);
        }
    }
    total = worst = 0;
    for (unsigned b = 0; b < BLOCKS; b++) {
        const uint32_t start = jim_cycles();
        process(m, 0);
        const uint32_t spent = jim_cycles() - start;
        total += spent;
        worst = spent > worst ? spent : worst;
    }
    report(name, label, count, total, worst);
}

int main(void)
{
    static const uint8_t chord[] = { 60, 64, 67, 72, 55, 48, 76, 79 };   /* eight notes up and down */
    static const uint8_t kit[] = { 36, 38, 40, 42, 45, 47, 50, 53 };     /* eight drum keys */
    jim_sim_puts("samplers (simulator estimate)\n");
    bench_reader("unity", 0);
    bench_reader("a fifth up", 700);
    bench_engine(&jim_engine_sampler, "sampler", "idle", chord, 0, 1, 0);
    bench_engine(&jim_engine_sampler, "sampler", "one voice", chord, 1, 0, 1);
    bench_engine(&jim_engine_sampler, "sampler", "four voices", chord, 4, 0, 1);
    bench_engine(&jim_engine_sampler, "sampler", "eight voices", chord, 8, 0, 1);
    bench_engine(&jim_engine_drumsampler, "drumsampler", "one voice", kit, 1, 1, -1);
    bench_engine(&jim_engine_drumsampler, "drumsampler", "four voices", kit, 4, 0, -1);
    bench_engine(&jim_engine_drumsampler, "drumsampler", "eight voices", kit, 8, 0, -1);
    shaped = 1;
    bench_engine(&jim_engine_drumsampler, "drumsampler", "eight voices, T2 shaped", kit, 8, 0, -1);
    return 0;
}
