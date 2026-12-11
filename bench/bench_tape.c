/*
 * Cycle benchmark for the tape (docs/plans/tape.md), in the Blackfin simulator: a 64-frame block (the host's chunk)
 * with a take on each of the eight tracks. Cases: stopped; playing (process: the tracks summed); playing through
 * process_tracks (for a mixer); recording on track 1 over its take; counting in (the tape still, its own click
 * sounding: no clock); running down after stop. E353: playing with the four stereo pairs linked (the tape pans
 * them itself); recording onto a linked pair, its tracks lent.
 *
 * Simulator cycles are an instruction-level estimate with no cache, SDRAM or stall model (docs/architecture.md,
 * "What simulator cycle counts mean"); the pool is in SDRAM on the unit, which this doesn't model (E87, E90).
 */
#include "jim/engines/tape.h"
#include "jim/platform/sim.h"

#define BLOCK 64u
#define CORE_HZ 400000000u
#define BUDGET_PER_BLOCK ((uint32_t)(((uint64_t)CORE_HZ * BLOCK) / JIM_SAMPLE_RATE))
#define BLOCKS 200u
#define POOL (12u * 22050u) /* 8 half-second takes, and room to record over one */

static uint64_t state_memory[JIM_TAPE_STATE_BYTES / 8u];
static int16_t pool[POOL];
static q31 in_l[BLOCK], in_r[BLOCK], out_l[BLOCK], out_r[BLOCK];
static q31 data[JIM_TAPE_TRACKS][BLOCK];
static q31 *tracks[JIM_TAPE_TRACKS];
static jim_tracks_status lent; /* the tracks service's state (E285) */
static const jim_tracks_service lent_service = { .state = &lent };

static void send(uint8_t type, uint8_t param, int down, int shift)
{
    const jim_event e = { 0, type, (uint8_t)shift, (uint8_t)down, param, 0 };
    jim_engine_tape.handle_event(state_memory, &e);
}

static void press(uint8_t key, int shift)
{
    send(JIM_EVENT_KEY, key, 1, shift);
    send(JIM_EVENT_KEY, key, 0, shift);
}

static void blocks(uint32_t n)
{
    while (n--) {
        jim_engine_tape.process(state_memory, in_l, in_r, out_l, out_r, BLOCK);
    }
}

static void to_start(void)
{
    send(JIM_EVENT_KEY, JIM_MKEY_STOP, 1, 0);
    press(JIM_MKEY_LEFT, 0);
    send(JIM_EVENT_KEY, JIM_MKEY_STOP, 0, 0);
}

static void record_start(void)
{
    send(JIM_EVENT_KEY, JIM_MKEY_REC, 1, 0);
    press(JIM_MKEY_PLAY, 0);
    send(JIM_EVENT_KEY, JIM_MKEY_REC, 0, 0);
}

/* A fresh tape with a half-second take on every track, the head at the start. */
static void prepare(void)
{
    for (uint32_t i = 0; i < sizeof state_memory / sizeof state_memory[0]; i++) {
        state_memory[i] = 0;
    }
    lent.count = JIM_TAPE_TRACKS;
    lent.lent = 0;
    for (uint32_t t = 0; t < JIM_TAPE_TRACKS; t++) {
        lent.track[t] = tracks[t];
    }
    const jim_module_config config = { .max_frames = BLOCK, .bulk = pool, .bulk_bytes = sizeof pool,
                                       .tracks = &lent_service };
    jim_engine_tape.init(state_memory, &config);
    for (unsigned t = 0; t < JIM_TAPE_TRACKS; t++) {
        press((uint8_t)(JIM_MKEY_T1 + t % 4u), t >= 4u);
        to_start();
        record_start();
        blocks(22050u / BLOCK);
        press(JIM_MKEY_STOP, 0);
        press(JIM_MKEY_STOP, 0);
    }
    press(JIM_MKEY_T1, 0);
    to_start();
}

static void report(const char *label, uint64_t total, uint32_t worst)
{
    const uint32_t mean = (uint32_t)(total / BLOCKS);
    const uint32_t tenths = (mean * 10u + BLOCK - 1u) / BLOCK;
    jim_sim_puts("tape 8 tracks | ");
    jim_sim_puts(label);
    jim_sim_puts(" | cycles/frame ");
    jim_sim_put_u32(tenths / 10u);
    jim_sim_puts(".");
    jim_sim_put_u32(tenths % 10u);
    jim_sim_puts(" | block mean ");
    jim_sim_put_u32(mean);
    jim_sim_puts(" worst ");
    jim_sim_put_u32(worst);
    jim_sim_puts(" | cpu/1000 ");
    jim_sim_put_u32((uint32_t)((uint64_t)mean * 1000u / BUDGET_PER_BLOCK));
    jim_sim_puts("\n");
}

enum { STOPPED, PLAYING, BY_TRACKS, RECORDING, COUNTING, RUNNING_DOWN, STOPPED_LENT, PAIRS_PLAYING, PAIR_RECORDING };

/* E353: tracks 2p + 1 and 2p + 2 linked (the first's key held, the second's pressed). */
static void link_pair(unsigned p)
{
    const uint8_t first = (uint8_t)(JIM_MKEY_T1 + (2u * p) % 4u), shift = p >= 2u;
    send(JIM_EVENT_KEY, first, 1, shift);
    press((uint8_t)(first + 1u), shift);
    send(JIM_EVENT_KEY, first, 0, shift);
}

static void bench(const char *label, int what)
{
    prepare();
    for (unsigned p = 0; what == PAIRS_PLAYING && p < JIM_TAPE_TRACKS / 2u; p++) {
        link_pair(p);
    }
    if (what == PAIR_RECORDING) {
        link_pair(0);
        record_start();
    }
    if (what == PLAYING || what == BY_TRACKS || what == RUNNING_DOWN || what == PAIRS_PLAYING) {
        press(JIM_MKEY_PLAY, 0);
        blocks(8);
    }
    if (what == RECORDING) {
        record_start();
    }
    if (what == COUNTING) {
        send(JIM_EVENT_TAP, 1, 0, 0); /* the count-in on */
        record_start();
    }
    if (what == RUNNING_DOWN) {
        press(JIM_MKEY_STOP, 0);
    }
    uint64_t total = 0;
    uint32_t worst = 0;
    for (uint32_t b = 0; b < BLOCKS; b++) {
        const uint32_t start = jim_cycles();
        /* E285: the tracks lent, as with a mixer */
        lent.lent = what == BY_TRACKS || what == STOPPED_LENT || what == PAIR_RECORDING ? JIM_TAPE_TRACKS : 0u;
        jim_engine_tape.process(state_memory, in_l, in_r, out_l, out_r, BLOCK);
        const uint32_t spent = jim_cycles() - start;
        total += spent;
        worst = spent > worst ? spent : worst;
    }
    report(label, total, worst);
}

int main(void)
{
    uint32_t seed = 1u;
    for (uint32_t i = 0; i < BLOCK; i++) {
        seed = seed * 1664525u + 1013904223u;
        in_l[i] = in_r[i] = (q31)(seed & 0xFFFFFF00u) >> 3;
    }
    for (uint32_t t = 0; t < JIM_TAPE_TRACKS; t++) {
        tracks[t] = data[t];
    }
    bench("stopped", STOPPED);
    bench("stopped, its tracks lent", STOPPED_LENT); /* E304: as it stands beside a mixer */
    bench("playing", PLAYING);
    bench("playing, its tracks lent", BY_TRACKS);
    bench("recording", RECORDING);
    bench("counting in, clicking", COUNTING); /* 200 blocks: 0.29 s, the first beat's click and the wait */
    bench("running down after stop", RUNNING_DOWN);
    bench("playing, four stereo pairs", PAIRS_PLAYING); /* E353 */
    bench("recording a stereo pair, its tracks lent", PAIR_RECORDING);
    return 0;
}
