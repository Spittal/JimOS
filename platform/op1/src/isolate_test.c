/*
 * jimos-os-isolatetest (E220, ADR 0019): isolated calls on the unit, measured, and three bad modules caught. Built only
 * into that image (JIM_TEST_ISOLATE); run from RAM only, never installed.
 *
 * The "modules" are plain functions compiled into the image and entered through the same path a module file's
 * callbacks take (jim_isolate_call, the platform's ops), in user mode, with their own windows in the arena:
 * - good: a process-like gain over a block, run isolated every audio block from start to end, beside the bad ones;
 * - bad_mmr: READS an MMR (DSPID, 0xFFE05000, a read-only identity register: PRM rev 2.2 p21-32). User mode faults
 *   before the access is made (p3-4), so nothing is ever written; even if it weren't, a read of DSPID changes nothing;
 * - bad_write: writes a word of the core's own memory (a sentinel in L1 bank A), checked unchanged after;
 * - bad_spin: loops for ever, from the audio path (budget 0.5 ms) and from the main loop (100 ms);
 * - bad_clock: moves CYCLES forward 2^30 (user mode may write it: p21-29) and returns; the call must put it back.
 * Each bad one must be stopped, named in the log and on screen, and never entered again; the audio plays on.
 */
#include "jim/hal.h"
#include "jim/gfx.h"
#include "jim/isolate.h"
#include "jim/platform/op1_cycles.h"
#include "jim/platform/op1_isolate.h"

#include <stdint.h>

void jim_op1_isolate_test_init(void);
void jim_op1_isolate_test_audio(const int32_t *in);
void jim_op1_isolate_test_main(uint32_t now_ms);

#define ARENA 0x03C00000u /* os_main.c leaves .slow's last 4 MB free in this image */
#define N 128u

typedef struct {
    int32_t acc;
    uint32_t calls;
} good_state;

/* The modules: user mode. Nothing here may write anything but its arguments' memory. */
static uint32_t good_gain(good_state *st, const int32_t *in, int32_t *out, uint32_t n)
{
    int32_t acc = st->acc;
    for (uint32_t i = 0; i < n; i++) {
        out[i] = (in[i] >> 1) + acc;
        acc ^= 1;
    }
    st->acc = acc;
    st->calls++;
    return n;
}

static uint32_t empty(void)
{
    return 0;
}

static uint32_t bad_mmr(void)
{
    return *(volatile uint32_t *)0xFFE05000u;
}

static uint32_t bad_write(volatile uint32_t *target)
{
    *target = 0xDEADBEEFu;
    return 1;
}

static uint32_t bad_spin(volatile uint32_t *mine)
{
    while (*mine != 0xFFFFFFFFu || 1) {
        (*mine)++;
    }
    return 0;
}

static uint32_t bad_clock(void)
{
    __asm__ volatile("R0 = CYCLES; R1 = 0x4000 (Z); R1 <<= 16; R0 = R0 + R1; CYCLES = R0;" : : : "R0", "R1");
    return 7;
}

/* The core's side. */
static volatile uint32_t sentinel = 0x5EA7u; /* L1 bank A (.bss is zeroed: set at start) */

static uint32_t op1_call(void *domain, const void *fn, const uint32_t *args, uint32_t nargs, uint32_t budget,
                         jim_isolate_end *end)
{
    jim_op1_ucall_result r;
    const uint32_t s = jim_op1_isolate_call((const jim_op1_domain *)domain, (uint32_t)fn, args, nargs, budget, &r);
    end->status = s;
    end->ret = r.ret;
    end->cause = r.cause;
    end->pc = r.pc;
    end->addr = r.addr;
    end->elapsed = r.elapsed;
    return s;
}

static const jim_isolation_ops ops = { op1_call };

enum { GOOD, EMPTY, MMR, WRITE, SPIN_AUDIO, SPIN_MAIN, CLOCK, MODS };
static const char *const names[MODS] = { "good", "empty", "bad_mmr", "bad_write", "bad_spin", "bad_spin_main",
                                         "bad_clock" };
static jim_op1_domain domains[MODS];
static jim_isolated mods[MODS];
static volatile uint32_t stage; /* what the audio path runs besides `good` */
static volatile uint32_t audio_done[MODS];
static int ready;

/* The measures (cycles), from the audio path and the main loop. */
static volatile uint32_t a_iso_n, a_iso_sum, a_iso_min = 0xFFFFFFFFu; /* good, isolated, from the audio path */
static volatile uint32_t a_dir_sum, a_dir_min = 0xFFFFFFFFu;            /* good, called directly, same memory */
static volatile uint32_t a_empty_sum, a_empty_min = 0xFFFFFFFFu;        /* empty, isolated */
static volatile uint32_t a_switch_sum, a_switch_min = 0xFFFFFFFFu;      /* empty, isolated, after good */
static volatile uint32_t a_empty_dir_min = 0xFFFFFFFFu;
static volatile uint32_t good_fails;

static int unload(const char *id, const char *why)
{
    char line[80];
    jim_str_copy(line, sizeof line, "unload hook: ");
    jim_str_append(line, sizeof line, id);
    jim_str_append(line, sizeof line, " (");
    jim_str_append(line, sizeof line, why);
    jim_str_append(line, sizeof line, ")");
    jim_hal_log(JIM_LOG_INFO, "isolate", line);
    return 0;
}

void jim_op1_isolate_test_init(void)
{
    sentinel = 0x5EA7u;
    jim_op1_isolate_init(ARENA);
    jim_os_isolation(&ops);
    jim_isolate_set_unload(unload);
    for (uint32_t i = 0; i < MODS; i++) {
        if (jim_op1_isolate_open(&domains[i], sizeof(good_state), N * 4u, 0)) {
            jim_hal_log(JIM_LOG_ERROR, "isolate", "no room in the arena");
            return;
        }
        mods[i].id = names[i];
        mods[i].name = names[i];
        mods[i].domain = &domains[i];
        mods[i].budget_audio = 200000u; /* 0.5 ms */
        mods[i].budget_main = 40000000u; /* 100 ms */
        (void)jim_isolate_add(&mods[i]);
    }
    ready = 1;
    jim_hal_log(JIM_LOG_INFO, "isolate", "on: arena 0x03C00000, DCPLB 12-15 the windows, IVTMR the budget");
}

static void minmax(volatile uint32_t *min, volatile uint32_t *sum, uint32_t v)
{
    if (v < *min) {
        *min = v;
    }
    *sum += v;
}

/* From the audio interrupt, after the render: `in` the master's left channel (core L1, readable in user mode). */
void jim_op1_isolate_test_audio(const int32_t *in)
{
    if (!ready) {
        return;
    }
    jim_op1_domain *g = &domains[GOOD];
    uint32_t args[4] = { g->state, (uint32_t)in, g->exchange, N };
    /* Which runs first alternates, so neither is always the one that finds the cache warm. */
    static uint32_t odd;
    odd ^= 1u;
    uint32_t t0, t1, t2;
    if (odd) {
        t0 = jim_op1_cycles();
        if (jim_isolate_call(&mods[GOOD], (const void *)good_gain, args, 4, 1, 0)) {
            good_fails++;
        }
        t1 = jim_op1_cycles();
        (void)good_gain((good_state *)g->state, in, (int32_t *)g->exchange, N); /* the same, not isolated */
        t2 = jim_op1_cycles();
    } else {
        const uint32_t d0 = jim_op1_cycles();
        (void)good_gain((good_state *)g->state, in, (int32_t *)g->exchange, N);
        t0 = jim_op1_cycles();
        if (jim_isolate_call(&mods[GOOD], (const void *)good_gain, args, 4, 1, 0)) {
            good_fails++;
        }
        t1 = jim_op1_cycles();
        t2 = t1 + (t0 - d0);
    }
    const uint32_t s0 = jim_op1_cycles();
    (void)jim_isolate_call(&mods[EMPTY], (const void *)empty, 0, 0, 1, 0); /* after good: its windows put in */
    const uint32_t e0 = jim_op1_cycles();
    (void)jim_isolate_call(&mods[EMPTY], (const void *)empty, 0, 0, 1, 0); /* again: the windows are in already */
    uint32_t t3 = jim_op1_cycles();
    (void)empty();
    uint32_t t4 = jim_op1_cycles();
    a_iso_n++;
    minmax(&a_iso_min, &a_iso_sum, t1 - t0);
    minmax(&a_dir_min, &a_dir_sum, t2 - t1);
    minmax(&a_empty_min, &a_empty_sum, t3 - e0);
    minmax(&a_switch_min, &a_switch_sum, e0 - s0);
    if (t4 - t3 < a_empty_dir_min) {
        a_empty_dir_min = t4 - t3;
    }
    const uint32_t s = stage;
    if (s >= MMR && s <= SPIN_AUDIO && !audio_done[s]) {
        audio_done[s] = 1;
        jim_op1_domain *d = &domains[s];
        uint32_t a[1] = { s == WRITE ? (uint32_t)&sentinel : d->state };
        const void *fn = s == MMR ? (const void *)bad_mmr : s == WRITE ? (const void *)bad_write : (const void *)bad_spin;
        (void)jim_isolate_call(&mods[s], fn, a, 1, 1, 0);
    }
}

static void say(const char *what, uint32_t v)
{
    char line[80], n[12];
    jim_str_copy(line, sizeof line, what);
    jim_decimal(n, (int32_t)v);
    jim_str_append(line, sizeof line, n);
    jim_hal_log(JIM_LOG_INFO, "isolate", line);
}

/* From the main loop, each pass. */
void jim_op1_isolate_test_main(uint32_t now_ms)
{
    static uint32_t start, next = 2000u, measured;
    if (!ready) {
        return;
    }
    if (!start) {
        start = now_ms ? now_ms : 1u;
    }
    const uint32_t t = now_ms - start;
    if (!measured && t >= 1000u) { /* the main loop's calls */
        measured = 1;
        uint32_t min = 0xFFFFFFFFu, sum = 0, dmin = 0xFFFFFFFFu;
        for (int i = 0; i < 1000; i++) {
            uint32_t a = jim_op1_cycles();
            (void)jim_isolate_call(&mods[EMPTY], (const void *)empty, 0, 0, 0, 0);
            uint32_t b = jim_op1_cycles();
            (void)empty();
            uint32_t c = jim_op1_cycles();
            min = b - a < min ? b - a : min;
            dmin = c - b < dmin ? c - b : dmin;
            sum += b - a;
        }
        say("main loop: an empty call isolated, min cycles ", min);
        say("main loop: an empty call isolated, mean cycles ", sum / 1000u);
        say("main loop: an empty call direct, min cycles ", dmin);
    }
    if (t >= next) {
        next += 2000u;
        const uint32_t n = a_iso_n ? a_iso_n : 1u;
        say("audio: good isolated, min cycles ", a_iso_min);
        say("audio: good isolated, mean cycles ", a_iso_sum / n);
        say("audio: good direct, min cycles ", a_dir_min);
        say("audio: good direct, mean cycles ", a_dir_sum / n);
        say("audio: empty isolated, min cycles ", a_empty_min);
        say("audio: empty isolated, mean cycles ", a_empty_sum / n);
        say("audio: empty isolated after good (windows put in), min cycles ", a_switch_min);
        say("audio: empty isolated after good (windows put in), mean cycles ", a_switch_sum / n);
        say("audio: empty direct, min cycles ", a_empty_dir_min);
        say("audio: blocks, good failed: ", good_fails);
        say("audio: good's own count of calls ", ((good_state *)domains[GOOD].state)->calls);
        say("sentinel (0x5EA7 = 24231): ", sentinel);
        a_iso_n = a_iso_sum = a_dir_sum = a_empty_sum = a_switch_sum = 0;
        a_iso_min = a_dir_min = a_empty_min = a_empty_dir_min = a_switch_min = 0xFFFFFFFFu;
    }
    if (t >= 6000u && stage < MMR) {
        jim_hal_log(JIM_LOG_WARN, "isolate", "audio path: bad_mmr reads DSPID");
        stage = MMR;
    } else if (t >= 8000u && stage == MMR) {
        jim_hal_log(JIM_LOG_WARN, "isolate", "audio path: bad_write writes the core's sentinel");
        stage = WRITE;
    } else if (t >= 10000u && stage == WRITE) {
        jim_hal_log(JIM_LOG_WARN, "isolate", "audio path: bad_spin loops for ever (budget 0.5 ms)");
        stage = SPIN_AUDIO;
    } else if (t >= 12000u && stage == SPIN_AUDIO) {
        stage = SPIN_MAIN;
        jim_hal_log(JIM_LOG_WARN, "isolate", "main loop: bad_spin_main loops for ever (budget 100 ms)");
        uint32_t a[1] = { domains[SPIN_MAIN].state };
        const uint32_t c0 = jim_op1_cycles();
        (void)jim_isolate_call(&mods[SPIN_MAIN], (const void *)bad_spin, a, 1, 0, 0);
        say("main loop: bad_spin_main back after cycles ", jim_op1_cycles() - c0);
        say("main loop: its own count of turns ", *(volatile uint32_t *)domains[SPIN_MAIN].state);
    } else if (t >= 14000u && stage == SPIN_MAIN) {
        stage = CLOCK;
        jim_hal_log(JIM_LOG_WARN, "isolate", "main loop: bad_clock moves CYCLES on 2^30");
        const uint32_t c0 = jim_op1_cycles();
        uint32_t r = 0;
        const int ok = jim_isolate_call(&mods[CLOCK], (const void *)bad_clock, 0, 0, 0, &r);
        const uint32_t c1 = jim_op1_cycles();
        say("main loop: bad_clock returned (0 ok) ", (uint32_t)ok);
        say("main loop: bad_clock's value ", r);
        say("main loop: CYCLES moved by (should be small) ", c1 - c0);
    }
    if (jim_isolate_service()) {
        say("sentinel after (0x5EA7 = 24231): ", sentinel);
    }
}
