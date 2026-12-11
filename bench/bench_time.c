/*
 * Cycle benchmark for the Time lane (docs/plans/m5-time.md), in the Blackfin simulator, per 64-frame chunk (audio.c's
 * CHUNK): the core's clock (publish and advance), endless, the arpeggiator's and twin's notes() while playing 1/32 steps
 * at 300 BPM (the most ticks and notes a second; twin with both its sequencers), the chord's and the key's events and
 * notes() with a note started and one ended every chunk (each chunk's busiest case), and the metronome's process while
 * clicking. Each over 2,000 chunks
 * (2.9 s), mean and worst. Simulator cycles are an instruction-level estimate with no cache, SDRAM or stall model
 * (docs/architecture.md, "What simulator cycle counts mean"); all of this is compiled C.
 */
#include "../core/os/src/clock.h"
#include "jim/engines/arp.h"
#include "jim/engines/chord.h"
#include "jim/engines/endless.h"
#include "jim/engines/key.h"
#include "jim/engines/metronome.h"
#include "jim/engines/twin.h"
#include "jim/platform/sim.h"
#include "../tests/support/transport_quiet.h"

#define CHUNK 64u
#define CHUNKS 2000u
#define BUDGET_PER_CHUNK 580498u /* 400 MHz x 64 / 44100 */

static uint64_t state[2048];
static jim_clock_counter counter;
static jim_transport_status shared; /* the transport service's state (E257), its clock the counter's */
static const jim_transport_service shared_transport = JIM_TRANSPORT_QUIET(&shared);

static void report(const char *label, uint32_t total, uint32_t worst)
{
    const uint32_t mean = total / CHUNKS;
    jim_sim_puts("time | ");
    jim_sim_puts(label);
    jim_sim_puts(" | chunk mean ");
    jim_sim_put_u32(mean);
    jim_sim_puts(" worst ");
    jim_sim_put_u32(worst);
    jim_sim_puts(" | cpu/100000 ");
    jim_sim_put_u32(mean * 100000u / BUDGET_PER_CHUNK);
    jim_sim_puts("\n");
}

static void bench_clock(void)
{
    jim_clock_init(&counter, 30000, 4);
    uint32_t total = 0, worst = 0;
    for (unsigned c = 0; c < CHUNKS; c++) {
        const uint32_t start = jim_cycles();
        jim_clock_publish(&counter);
        jim_clock_advance(&counter, CHUNK);
        const uint32_t spent = jim_cycles() - start;
        total += spent;
        worst = spent > worst ? spent : worst;
    }
    report("clock publish + advance", total, worst);
}

/* A note effect, set up by `events`, then its notes() per chunk. */
static void bench_notes(const char *label, const jim_module *m, const jim_event *events, unsigned count)
{
    for (uint32_t i = 0; i < sizeof state / sizeof state[0]; i++) {
        state[i] = 0;
    }
    jim_clock_init(&counter, 30000, 4);
    const jim_module_config config = { .max_frames = CHUNK, .transport = &shared_transport };
    m->init(state, &config);
    for (unsigned i = 0; i < count; i++) {
        m->handle_event(state, &events[i]);
    }
    uint32_t total = 0, worst = 0, made = 0;
    for (unsigned c = 0; c < CHUNKS; c++) {
        shared.clock = *jim_clock_publish(&counter);
        jim_event out[JIM_NOTES_MAX];
        const uint32_t start = jim_cycles();
        made += m->notes(state, CHUNK, out, JIM_NOTES_MAX);
        const uint32_t spent = jim_cycles() - start;
        total += spent;
        worst = spent > worst ? spent : worst;
        jim_clock_advance(&counter, CHUNK);
    }
    report(label, total, worst);
    if (!made) {
        jim_sim_puts("time | ERROR: it played nothing\n");
    }
}

/* A note effect that answers notes played (the chord, the key), set up by `events`; then every chunk a note started,
 * the one before it ended, and notes(): handle_event's work and notes()' together. */
static void bench_played(const char *label, const jim_module *m, const jim_event *events, unsigned count)
{
    for (uint32_t i = 0; i < sizeof state / sizeof state[0]; i++) {
        state[i] = 0;
    }
    const jim_module_config config = { .max_frames = CHUNK };
    m->init(state, &config);
    for (unsigned i = 0; i < count; i++) {
        m->handle_event(state, &events[i]);
    }
    uint32_t total = 0, worst = 0, made = 0;
    for (unsigned c = 0; c < CHUNKS; c++) {
        const jim_event on = { 0, JIM_EVENT_NOTE_ON, (uint8_t)(36u + c % 48u), 100, 0, 0 };
        const jim_event off = { 0, JIM_EVENT_NOTE_OFF, (uint8_t)(36u + (c + 47u) % 48u), 0, 0, 0 };
        jim_event out[JIM_NOTES_MAX];
        const uint32_t start = jim_cycles();
        m->handle_event(state, &off);
        m->handle_event(state, &on);
        made += m->notes(state, CHUNK, out, JIM_NOTES_MAX);
        const uint32_t spent = jim_cycles() - start;
        total += spent;
        worst = spent > worst ? spent : worst;
    }
    report(label, total, worst);
    if (!made) {
        jim_sim_puts("time | ERROR: it played nothing\n");
    }
}

static void bench_metronome(void)
{
    for (uint32_t i = 0; i < sizeof state / sizeof state[0]; i++) {
        state[i] = 0;
    }
    jim_clock_init(&counter, 30000, 4);
    const jim_module_config config = { .max_frames = CHUNK, .transport = &shared_transport };
    jim_engine_metronome.init(state, &config);
    counter.running = 1; /* playing: the click sounds */
    q31 left[CHUNK], right[CHUNK];
    uint32_t total = 0, worst = 0;
    for (unsigned c = 0; c < CHUNKS; c++) {
        shared.clock = *jim_clock_publish(&counter);
        const uint32_t start = jim_cycles();
        jim_engine_metronome.process(state, 0, 0, left, right, CHUNK);
        const uint32_t spent = jim_cycles() - start;
        total += spent;
        worst = spent > worst ? spent : worst;
        jim_clock_advance(&counter, CHUNK);
    }
    report("metronome process, clicking at 300 BPM", total, worst);
}

#define NOTE(t, n, shift) { .type = (t), .note = (n), .velocity = 100, .param = (shift) }

int main(void)
{
    jim_sim_puts("time (simulator estimate; per 64-frame chunk)\n");
    bench_clock();
    static const jim_event endless_events[] = {
        NOTE(JIM_EVENT_NOTE_ON, 60, JIM_NOTE_SHIFT), NOTE(JIM_EVENT_NOTE_OFF, 60, 0),
        NOTE(JIM_EVENT_NOTE_ON, 64, JIM_NOTE_SHIFT), NOTE(JIM_EVENT_NOTE_OFF, 64, 0),
        NOTE(JIM_EVENT_NOTE_ON, 67, JIM_NOTE_SHIFT), NOTE(JIM_EVENT_NOTE_OFF, 67, 0),
        { .type = JIM_EVENT_PARAM, .param = JIM_ENDLESS_PARAM_STEP, .value = Q15_MAX }, /* 1/32T */
        { .type = JIM_EVENT_PARAM, .param = JIM_ENDLESS_PARAM_SWING, .value = 19661 },
        NOTE(JIM_EVENT_NOTE_ON, 62, 0),
    };
    bench_notes("endless notes(), 1/32T at 300 BPM", &jim_engine_endless, endless_events,
                sizeof endless_events / sizeof endless_events[0]);
    static const jim_event arp_events[] = {
        { .type = JIM_EVENT_PARAM, .param = JIM_ARP_PARAM_STEP, .value = Q15_MAX },
        { .type = JIM_EVENT_PARAM, .param = JIM_ARP_PARAM_MODE, .value = 24575 }, /* all */
        { .type = JIM_EVENT_PARAM, .param = JIM_ARP_PARAM_LENGTH, .value = 0 },   /* 1 tick: an end every note */
        NOTE(JIM_EVENT_NOTE_ON, 60, 0), NOTE(JIM_EVENT_NOTE_ON, 64, 0), NOTE(JIM_EVENT_NOTE_ON, 67, 0),
        NOTE(JIM_EVENT_NOTE_ON, 71, 0),
    };
    bench_notes("arp notes(), 1/32T at 300 BPM", &jim_engine_arp, arp_events, sizeof arp_events / sizeof arp_events[0]);
    static const jim_event twin_events[] = {
        { .type = JIM_EVENT_PARAM, .param = JIM_TWIN_PARAM_STEP, .value = Q15_MAX }, /* 1/32T */
        { .type = JIM_EVENT_PARAM, .param = JIM_TWIN_PARAM_SWING, .value = 19661 },
        NOTE(JIM_EVENT_NOTE_ON, 56, 0), /* a4: a 16th every step */
        NOTE(JIM_EVENT_NOTE_ON, 69, 0), /* b5: a trill, every step */
    };
    bench_notes("twin notes(), both sequencers, 1/32T at 300 BPM", &jim_engine_twin, twin_events,
                sizeof twin_events / sizeof twin_events[0]);
    static const jim_event chord_events[] = { /* six notes added: the most */
        { .type = JIM_EVENT_TURN, .param = JIM_CHORD_PARAM_INTERVAL_C, .value = 10 },
        { .type = JIM_EVENT_TURN, .param = JIM_CHORD_PARAM_INTERVAL_D, .value = -12 },
        { .type = JIM_EVENT_TAP, .param = 3 },
        { .type = JIM_EVENT_TURN, .param = JIM_CHORD_PARAM_INTERVAL_A, .value = 14 },
        { .type = JIM_EVENT_TURN, .param = JIM_CHORD_PARAM_INTERVAL_B, .value = -5 },
        { .type = JIM_EVENT_TURN, .param = JIM_CHORD_PARAM_VELOCITY_A, .value = -40 },
    };
    bench_played("chord, six added: a note on and off a chunk", &jim_engine_chord, chord_events,
                 sizeof chord_events / sizeof chord_events[0]);
    static const jim_event key_events[] = { /* the major pentatonic: the farthest a note moves, down or up */
        { .type = JIM_EVENT_PARAM, .param = JIM_INKEY_PARAM_SCALE, .value = 9 * Q15_MAX / (JIM_INKEY_SCALES - 1) },
    };
    bench_played("key: a note on and off a chunk", &jim_engine_key, key_events, 1);
    bench_metronome();
    return 0;
}
