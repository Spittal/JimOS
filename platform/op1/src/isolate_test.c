/*
 * jimos-os-isolatetest (E220, E221, E234; ADR 0019): isolated calls on the unit, measured, drawing measured, and bad
 * modules caught. Built only into that image (JIM_TEST_ISOLATE); run from RAM only, never installed.
 *
 * The "modules" are plain functions compiled into the image and entered through the platform's isolated call
 * (jim_op1_isolate_call, as a module file's callbacks are: isolate_ops.c), in user mode, with their own windows in the
 * arena (isolation is on in every jimos-os image: os_main.c, isolate_ops.c):
 * - good: a process-like gain over a block, run isolated every audio block from start to end, beside the bad ones;
 * - kit: from the main loop, a draw() through the core's own isolated call (jim_isolated_draw, E234): the UI kit's code
 *   in user mode, writing only the draw window; its list checked and joined to the frame's; its cost against the same
 *   draw() made directly;
 * - bad_mmr: READS an MMR (DSPID, 0xFFE05000, a read-only identity register: PRM rev 2.2 p21-32). User mode faults
 *   before the access is made (p3-4), so nothing is ever written; even if it weren't, a read of DSPID changes nothing;
 * - bad_write: writes a word of the core's own memory (a sentinel in L1 bank A), checked unchanged after;
 * - bad_spin: loops for ever, from the audio path (budget 0.5 ms) and from the main loop (100 ms);
 * - bad_bus (E251): READS a word just above the SDRAM (0x04000000), through a window this test alone gives it (a real
 *   module has no CPLB there: its read is an exception, "read outside its memory"). The EBIU answers such an access
 *   with a bus error "and the access does not occur" (HRM rev 1.2 p7-26, "SDRAM External Bank Size"; p7-7, "Error
 *   Detection": no external bus cycle, so nothing on the board sees it), which the core takes as the hardware error
 *   interrupt, HWERRCAUSE 0x03 (PRM rev 2.2 Table 4-11). From the audio path it returns at once (the error found at
 *   the call's end); from the main loop it works on for a while (the error taken while it runs);
 * - bad_clock: moves CYCLES forward 2^30 (user mode may write it: p21-29) and returns; the call must put it back;
 * - bad_draw_out: a draw() that points its canvas's list at the core's sentinel and fills: the kit's own write, made
 *   for it in user mode, lands outside the window and faults (the sentinel checked unchanged);
 * - bad_draw_write: a draw() that writes the sentinel itself while its window is open;
 * - bad_list: a draw() that leaves a call in its list the library never writes (an unknown kind): refused by the
 *   core's check, the module dead, nothing of it in the frame;
 * - bad_image_mmr: a draw() whose image's pixels are an MMR's address (SWRST): refused by the check, never read;
 * - E331, the stacks: deep_audio and deep_main recurse to near the whole of their user stacks (the audio path's 1248
 *   bytes, the main loop's 256 KB) and return right; bad_deep_audio and bad_deep_main recurse without end, run past
 *   their stacks' bottoms into the guard pages below them (small pages 0 and 255), and must be stopped there, a
 *   fault at an address in the guard, the guards' words unchanged.
 * - E379, the four windows: walk writes a word in each of four, then six small pages of a run of its own in turn
 *   (four: no miss once they are in; six: a miss an access, each its own page put in) and its sums must be right;
 *   bad_neighbour, called next, reads one of walk's pages: a fault there (the windows are the domain's own).
 * Each bad one must be stopped, named in the log, and never entered again; the audio plays on.
 */
#include "jim/hal.h"
#include "jim/isolate.h"
#include "jim/os.h"
#include "jim/gfx.h"
#include "jim/path.h"
#include "jim/ui.h"
#include "jim/platform/op1_cache.h"
#include "jim/platform/op1_cycles.h"
#include "jim/platform/op1_isolate.h"

#include <stdint.h>

void jim_op1_isolate_test_init(void);
void jim_op1_isolate_test_audio(const int32_t *in);
void jim_op1_isolate_test_main(uint32_t now_ms);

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

/* E222: a main-loop call that works on its stack for about 20 ms, the audio path's calls preempting it many times:
 * each must give it back its own stack (USP). */
static uint32_t stack_work(uint32_t turns)
{
    volatile uint32_t a[64];
    uint32_t sum = 0;
    for (uint32_t t = 0; t < turns; t++) {
        for (uint32_t i = 0; i < 64u; i++) {
            a[i] = i + t;
        }
        for (uint32_t i = 0; i < 64u; i++) {
            sum += a[i];
        }
    }
    return sum;
}

/* E379: a word in each of `pages` 4 KB pages from `base`, in turn, `turns` times; their sum. */
static uint32_t walk(volatile uint32_t *base, uint32_t pages, uint32_t turns)
{
    uint32_t sum = 0;
    for (uint32_t t = 0; t < turns; t++) {
        for (uint32_t p = 0; p < pages; p++) {
            base[p * 1024u] += p + 1u;
        }
    }
    for (uint32_t p = 0; p < pages; p++) {
        sum += base[p * 1024u];
    }
    return sum;
}

static uint32_t peek(const volatile uint32_t *at)
{
    return *at;
}

static uint32_t bad_bus(const volatile uint32_t *nowhere, uint32_t turns, volatile uint32_t *mine)
{
    uint32_t v = *nowhere;
    for (uint32_t i = 0; i < turns; i++) { /* how far it gets before the error is taken: counted in its own memory */
        *mine = i + 1u;
    }
    return v;
}

/* E331: a level of 256 bytes and its frame; not a tail call, so each level stays on the stack. */
__attribute__((noinline)) static uint32_t deep(uint32_t n)
{
    volatile uint32_t a[64];
    a[0] = n;
    a[63] = n + 1u;
    if (n == 0) {
        return a[0];
    }
    return deep(n - 1u) + a[63];
}

static uint32_t bad_clock(void)
{
    __asm__ volatile("R0 = CYCLES; R1 = 0x4000 (Z); R1 <<= 16; R0 = R0 + R1; CYCLES = R0;" : : : "R0", "R1");
    return 7;
}

/* Drawing (E234), through the core's jim_isolated_draw: these are a module's draw(). */
static volatile uint32_t sentinel = 0x5EA7u; /* L1 bank A (.bss is zeroed: set at start) */

static void kit_draw(const void *state, const jim_canvas *c)
{
    (void)state;
    for (int i = 0; i < 20; i++) {
        jim_fill(c, 10 + i, 10, 30 + i, 20, JIM_RGB(255, 0, 0));
        jim_text(c, 10, 30 + i, 1, "kit", JIM_RGB(255, 255, 255));
        int16_t words[64];
        jim_path p;
        jim_path_begin(&p, words, 64);
        jim_move(&p, (40 + i) * JIM_SUB, 40 * JIM_SUB);
        jim_line_to(&p, (90 + i) * JIM_SUB, 80 * JIM_SUB);
        jim_line_to(&p, (60 + i) * JIM_SUB, 100 * JIM_SUB);
        const jim_style st = { .colour = JIM_RGB(0, 255, 0), .alpha = 256, .width = 2 * JIM_SUB };
        jim_stroke(c, &p, &st);
        jim_ui_note("isotest", "kit", i, 0, 1, 1);
    }
}

static void empty_draw(const void *state, const jim_canvas *c)
{
    (void)state;
    (void)c;
}

static void bad_draw_out(const void *state, const jim_canvas *c)
{
    (void)state;
    c->list->words = (uint16_t *)(uintptr_t)&sentinel; /* its own canvas's list: in the window, its to write */
    c->list->used = 0;
    c->list->max = 64;
    jim_fill(c, 0, 0, 10, 10, 0); /* the kit then writes the sentinel for it: a fault */
}

static void bad_draw_write(const void *state, const jim_canvas *c)
{
    (void)state;
    (void)c;
    sentinel = 0xDEADBEEFu;
}

static void bad_list(const void *state, const jim_canvas *c)
{
    (void)state;
    jim_fill(c, 0, 0, 10, 10, 0);
    c->list->words[c->list->used - 7u] = 0x77u; /* the fill's kind: none the library writes */
}

static void bad_image_mmr(const void *state, const jim_canvas *c)
{
    (void)state;
    jim_image(c, (const jim_rgb565 *)0xFFC00100u, 4, 0, 0, 2, 2); /* SWRST: a read clears it (E69) */
}

/* The core's side. */
enum { GOOD, EMPTY, MMR, WRITE, SPIN_AUDIO, SPIN_MAIN, CLOCK, DRAWS, STACK, BUS_AUDIO, BUS_MAIN, DEEP_AUDIO,
       BAD_DEEP_AUDIO, DEEP_MAIN, BAD_DEEP_MAIN, WALK, BAD_NEIGHBOUR, DONE, MODS };
static const char *const names[MODS] = { "good", "empty", "bad_mmr", "bad_write", "bad_spin", "bad_spin_main",
                                         "bad_clock", "draws", "stack_main", "bad_bus", "bad_bus_main",
                                         "deep_audio", "bad_deep_audio", "deep_main", "bad_deep_main", "walk",
                                         "bad_neighbour", "done" };
/* E331: deep()'s levels that fit each stack with room to spare (about 276 bytes a level), and the guards' addresses */
#define DEEP_AUDIO_LEVELS 3u
#define DEEP_MAIN_LEVELS 900u
#define GUARD_AUDIO_AT 0x03C00000u
#define GUARD_MAIN_AT (0x03C00000u + (1u << 20) - 4096u)
#define GUARD_WORD 0x6A7Du
static volatile uint32_t deep_audio_ret = 0xFFFFFFFFu;
#define NOWHERE 0x04000000u /* the first address above the 64 MB of SDRAM (ADR 0009: EBIU_SDBCTL's EBSZ) */
const jim_op1_ucall_frame *jim_op1_isolate_frame(int audio); /* isolate.c */
static volatile uint32_t stamps_audio[8], stamps_audio_total = 0xFFFFFFFFu;
/* The drawing modules: descriptors the core's isolation opens as a loaded file's (no file: nothing to check). */
enum { KIT, DRAW_OUT, DRAW_WRITE, LIST, IMAGE, EMPTY_DRAW, DRAWERS };
static const jim_module drawers[DRAWERS] = {
    { .id = "isotest.kit", .name = "kit", .kind = JIM_MODULE_EFFECT, .state_size = 32, .draw = kit_draw },
    { .id = "isotest.out", .name = "bad_draw_out", .kind = JIM_MODULE_EFFECT, .state_size = 32, .draw = bad_draw_out },
    { .id = "isotest.write", .name = "bad_draw_write", .kind = JIM_MODULE_EFFECT, .state_size = 32,
      .draw = bad_draw_write },
    { .id = "isotest.list", .name = "bad_list", .kind = JIM_MODULE_EFFECT, .state_size = 32, .draw = bad_list },
    { .id = "isotest.image", .name = "bad_image_mmr", .kind = JIM_MODULE_EFFECT, .state_size = 32,
      .draw = bad_image_mmr },
    { .id = "isotest.empty", .name = "empty_draw", .kind = JIM_MODULE_EFFECT, .state_size = 32, .draw = empty_draw },
};
static void *drawer_state[DRAWERS];
static jim_list frame_list __attribute__((section(".sdram")));
static uint16_t frame_words[32768] __attribute__((section(".sdram")));
static jim_op1_domain domains[MODS] __attribute__((section(".sdram"))); /* where the miss handler may read them */
static uint32_t homes[MODS]; /* each one's page (4 KB) */
static volatile uint8_t dead[MODS];
static jim_op1_ucall_result ends[MODS] __attribute__((section(".sdram"))); /* E331: L1 bank A is full */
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

/* An isolated call of module `i`; 0 and its return, or -1 (dead, now or before). */
static int run(uint32_t i, const void *fn, const uint32_t *args, uint32_t nargs, uint32_t budget, uint32_t *ret)
{
    if (dead[i]) {
        return -1;
    }
    jim_op1_ucall_result r;
    const uint32_t s = jim_op1_isolate_call(&domains[i], (uint32_t)fn, args, nargs, budget, 0, &r);
    if (s != JIM_OP1_UCALL_RETURNED) {
        ends[i] = r;
        dead[i] = 1;
        return -1;
    }
    if (ret) {
        *ret = r.ret;
    }
    return 0;
}

static void say(const char *what, uint32_t v)
{
    char line[96], n[12];
    jim_str_copy(line, sizeof line, what);
    jim_decimal(n, (int32_t)v);
    jim_str_append(line, sizeof line, n);
    jim_hal_log(JIM_LOG_INFO, "isolate", line);
}

static void say_hex(const char *what, uint32_t v)
{
    char line[96], n[12];
    jim_str_copy(line, sizeof line, what);
    jim_hex(n, v, 8);
    jim_str_append(line, sizeof line, n);
    jim_hal_log(JIM_LOG_INFO, "isolate", line);
}

void jim_op1_isolate_test_init(void)
{
    sentinel = 0x5EA7u;
    if (!jim_op1_isolate_on()) {
        jim_hal_log(JIM_LOG_ERROR, "isolate", "isolation is off");
        return;
    }
    for (uint32_t i = 0; i < MODS; i++) {
        uint32_t got = 0;
        jim_op1_isolate_open(&domains[i]);
        homes[i] = jim_op1_isolate_take(&domains[i], sizeof(good_state) + N * 4u, 0, &got);
        if (!homes[i]) {
            jim_hal_log(JIM_LOG_ERROR, "isolate", "no room in the arena");
            return;
        }
        jim_op1_isolate_wipe(&domains[i], homes[i], got);
    }
    for (uint32_t i = 0; i < DRAWERS; i++) {
        const char *why = 0;
        if (jim_isolate_open(&drawers[i], 0, 0, &why) != 0 ||
            !(drawer_state[i] = jim_isolate_state(&drawers[i], 32u, 32u))) {
            jim_hal_log(JIM_LOG_ERROR, "isolate", why ? why : "a drawing module didn't open");
            return;
        }
    }
    for (uint32_t k = 0; k < 4096u; k += 4u) { /* E331: the guards, written by the core (entry 10: supervisor writes) */
        *(volatile uint32_t *)(GUARD_AUDIO_AT + k) = GUARD_WORD;
        *(volatile uint32_t *)(GUARD_MAIN_AT + k) = GUARD_WORD;
    }
    ready = 1;
    jim_hal_log(JIM_LOG_INFO, "isolate", "test on: arena 0x03C00000 and 0x01C00000, DCPLB 11-15 the windows, IVTMR the "
                                         "budget");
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
    const uint32_t home = homes[GOOD];
    int32_t *out = (int32_t *)(home + 64u);
    uint32_t args[4] = { home, (uint32_t)in, (uint32_t)out, N };
    /* Which runs first alternates, so neither is always the one that finds the cache warm. */
    static uint32_t odd;
    odd ^= 1u;
    uint32_t t0, t1, t2;
    if (odd) {
        t0 = jim_op1_cycles();
        good_fails += run(GOOD, (const void *)good_gain, args, 4, 200000u, 0) != 0;
        t1 = jim_op1_cycles();
        (void)good_gain((good_state *)home, in, out, N); /* the same, not isolated */
        t2 = jim_op1_cycles();
    } else {
        const uint32_t d0 = jim_op1_cycles();
        (void)good_gain((good_state *)home, in, out, N);
        t0 = jim_op1_cycles();
        good_fails += run(GOOD, (const void *)good_gain, args, 4, 200000u, 0) != 0;
        t1 = jim_op1_cycles();
        t2 = t1 + (t0 - d0);
    }
    const uint32_t s0 = jim_op1_cycles();
    (void)run(EMPTY, (const void *)empty, 0, 0, 200000u, 0); /* after good: its windows put in */
    const uint32_t e0 = jim_op1_cycles();
    (void)run(EMPTY, (const void *)empty, 0, 0, 200000u, 0); /* again: the windows are in already */
    uint32_t t3 = jim_op1_cycles();
    if (t3 - e0 < stamps_audio_total) { /* E253: the cheapest call's stages */
        stamps_audio_total = t3 - e0;
        const jim_op1_ucall_frame *f = jim_op1_isolate_frame(1);
        for (uint32_t k = 0; k < 7u; k++) {
            stamps_audio[k] = f->spare[k];
        }
        stamps_audio[7] = e0;
    }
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
    if ((s == MMR || s == WRITE || s == SPIN_AUDIO || s == BUS_AUDIO) && !audio_done[s]) {
        audio_done[s] = 1;
        uint32_t a[3] = { s == WRITE ? (uint32_t)&sentinel : s == BUS_AUDIO ? NOWHERE : homes[s], 0, homes[s] };
        const void *fn = s == MMR     ? (const void *)bad_mmr
                         : s == WRITE ? (const void *)bad_write
                         : s == BUS_AUDIO ? (const void *)bad_bus
                                          : (const void *)bad_spin;
        (void)run(s, fn, a, 3, 200000u, 0);
    }
    if ((s == DEEP_AUDIO || s == BAD_DEEP_AUDIO) && !audio_done[s]) { /* E331 */
        audio_done[s] = 1;
        uint32_t a[1] = { s == DEEP_AUDIO ? DEEP_AUDIO_LEVELS : 0xFFFFFFFFu }, r = 0xFFFFFFFFu;
        if (run(s, (const void *)deep, a, 1, 200000u, &r) == 0) {
            deep_audio_ret = r;
        }
    }
}

/* E331: the guards' words as the core wrote them: 1 if every one is. */
static uint32_t guards_whole(void)
{
    for (uint32_t k = 0; k < 4096u; k += 4u) {
        if (*(volatile uint32_t *)(GUARD_AUDIO_AT + k) != GUARD_WORD ||
            *(volatile uint32_t *)(GUARD_MAIN_AT + k) != GUARD_WORD) {
            return 0;
        }
    }
    return 1;
}

/* deep(n)'s value: n + the sum of 1 .. n */
static uint32_t deep_want(uint32_t n)
{
    return n + n * (n + 1u) / 2u;
}

static void report(void)
{
    for (uint32_t i = 0; i < MODS; i++) {
        if (dead[i] == 1) {
            dead[i] = 2;
            char line[96];
            jim_str_copy(line, sizeof line, names[i]);
            jim_str_append(line, sizeof line,
                           ends[i].status == JIM_OP1_UCALL_OVERRUN ? " stopped: overrun"
                           : (ends[i].cause & ~0x1Fu) == JIM_OP1_CAUSE_HWERR
                               ? " stopped: a bus error (cause 0x200 + HWERRCAUSE; pc near it)"
                               : " stopped: fault");
            jim_hal_log(JIM_LOG_ERROR, "isolate", line);
            say_hex("  cause ", ends[i].cause);
            say_hex("  pc ", ends[i].pc);
            say_hex("  addr ", ends[i].addr);
            say("sentinel after (0x5EA7 = 24231): ", sentinel);
        }
    }
}

/* E251: a window on nothing for bad_bus, in its domain's second entry: 4 KB at NOWHERE, user reads, not cached (PRM
 * rev 2.2 p6-63). Only this test makes one; the arena's allocator never gives an address outside the arena. */
static void window_on_nowhere(uint32_t i)
{
    domains[i].addr[1] = NOWHERE;
    domains[i].data[1] = 0x00010000u | 0x00000004u | 0x00000001u; /* PAGE_4KB | CPLB_USER_RD | CPLB_VALID */
}

/* E253: a call's stages from its stamps (isolate_entry.S, JIM_ISOLATE_STAMPS; all 0 without). `before`: CYCLES before
 * the C call, `after`: after it. */
static void say_stamps(const char *who, const volatile uint32_t *st, uint32_t before, uint32_t after)
{
    if (!st[0]) {
        return;
    }
    jim_hal_log(JIM_LOG_INFO, "isolate", who);
    say("  C before the entry ", st[0] - before);
    say("  the entry to the RTI into the module ", st[1] - st[0]);
    say("  the module and its exception back ", st[2] - st[1]);
    say("  the exception's work to the way back raised ", st[3] - st[2]);
    if (st[5]) {
        say("  to IVG15 ", st[4] - st[3]);
        say("  to IVG14 ", st[5] - st[4]);
        say("  IVG14 to the RTS ", st[6] - st[5]);
    } else {
        say("  to IVG15 ", st[4] - st[3]);
        say("  IVG15 to the RTS ", st[6] - st[4]);
    }
    say("  C after ", after - st[6]);
}

/* E252: this image has no modules of its own and mounts no storage; module files are pushed into it (`jimos module
 * push`, isolated). A push fills no place, so once the bad modules are done the synth's place walks through every
 * synth that is loaded, 3 s each (the drum's takes its first), for them to be played with `jimos do`: each one's
 * state and bulk then come from its own pages (isolate.c), and are given back when the next takes the place. */
static void walk_synths(uint32_t t)
{
    static uint32_t next = 22000u, at;
    if (t < next) {
        return;
    }
    next = t + 3000u;
    const jim_module *const *list = 0;
    unsigned n = jim_os_instruments(JIM_UNIT_SYNTH, &list);
    if (n) {
        const jim_module *m = list[at++ % n];
        char line[96], us[12];
        const uint32_t c0 = jim_op1_cycles();
        const int r = jim_os_set_source(JIM_UNIT_SYNTH, m, 0, 0, 0, 0, 0);
        jim_decimal(us, (int32_t)((jim_op1_cycles() - c0) / 400u)); /* 400 MHz */
        jim_str_copy(line, sizeof line, "the synth's place: ");
        jim_str_append(line, sizeof line, m->id);
        jim_str_append(line, sizeof line, r == 0 ? ", placed in us " : ": refused, after us ");
        jim_str_append(line, sizeof line, us);
        jim_hal_log(JIM_LOG_INFO, "isolate", line);
    }
    n = jim_os_instruments(JIM_UNIT_DRUM, &list);
    if (n && !jim_os_slot_module(JIM_UNIT_DRUM, 0)) {
        (void)jim_os_set_source(JIM_UNIT_DRUM, list[0], 0, 0, 0, 0, 0);
    }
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
    walk_synths(t);
    if (!measured && t >= 1000u) { /* the main loop's calls */
        measured = 1;
        uint32_t min = 0xFFFFFFFFu, sum = 0, dmin = 0xFFFFFFFFu;
        static uint32_t st[8];
        uint32_t st_a = 0, st_b = 0;
        for (int i = 0; i < 1000; i++) {
            uint32_t a = jim_op1_cycles();
            (void)run(EMPTY, (const void *)empty, 0, 0, 40000000u, 0);
            uint32_t b = jim_op1_cycles();
            if (b - a < min) {
                const jim_op1_ucall_frame *f = jim_op1_isolate_frame(0);
                for (uint32_t k = 0; k < 7u; k++) {
                    st[k] = f->spare[k];
                }
                st[5] = 0; /* no IVG14 from the main loop */
                st_a = a;
                st_b = b;
            }
            (void)empty();
            uint32_t c = jim_op1_cycles();
            min = b - a < min ? b - a : min;
            dmin = c - b < dmin ? c - b : dmin;
            sum += b - a;
        }
        say("main loop: an empty call isolated, min cycles ", min);
        say("main loop: an empty call isolated, mean cycles ", sum / 1000u);
        say("main loop: an empty call direct, min cycles ", dmin);
        say_stamps("main loop: the cheapest empty call's stages (cycles)", st, st_a, st_b);
        /* E234: kit_draw through the core's isolated draw (the window, the check, the join), against it direct */
        jim_canvas c = jim_list_canvas(&frame_list, frame_words, 32768u, 320, 160);
        uint32_t imin = 0xFFFFFFFFu, isum = 0, kmin = 0xFFFFFFFFu, ksum = 0, calls = 0, imiss = 0, kmiss = 0;
        uint32_t emin = 0xFFFFFFFFu, emiss = 0;
        for (int i = 0; i < 100; i++) {
            c = jim_list_canvas(&frame_list, frame_words, 32768u, 320, 160);
            jim_ui_begin();
            const uint32_t m0 = jim_op1_dcache_misses();
            const uint32_t a = jim_op1_cycles();
            jim_isolated_draw(&drawers[KIT], drawer_state[KIT], &c);
            const uint32_t b = jim_op1_cycles();
            imiss += jim_op1_dcache_misses() - m0;
            calls = frame_list.calls;
            c = jim_list_canvas(&frame_list, frame_words, 32768u, 320, 160);
            const uint32_t m1 = jim_op1_dcache_misses();
            const uint32_t d = jim_op1_cycles();
            kit_draw(drawer_state[KIT], &c);
            const uint32_t e = jim_op1_cycles();
            kmiss += jim_op1_dcache_misses() - m1;
            c = jim_list_canvas(&frame_list, frame_words, 32768u, 320, 160);
            const uint32_t m2 = jim_op1_dcache_misses();
            const uint32_t f0 = jim_op1_cycles();
            jim_isolated_draw(&drawers[EMPTY_DRAW], drawer_state[EMPTY_DRAW], &c);
            const uint32_t f1 = jim_op1_cycles();
            emiss += jim_op1_dcache_misses() - m2;
            emin = f1 - f0 < emin ? f1 - f0 : emin;
            imin = b - a < imin ? b - a : imin;
            kmin = e - d < kmin ? e - d : kmin;
            isum += b - a;
            ksum += e - d;
        }
        say("main loop: kit_draw isolated, min cycles ", imin);
        say("main loop: kit_draw isolated, mean cycles ", isum / 100u);
        say("main loop: kit_draw direct, min cycles ", kmin);
        say("main loop: kit_draw direct, mean cycles ", ksum / 100u);
        say("main loop: kit_draw isolated, DCPLB misses a call (x100) ", imiss);
        say("main loop: kit_draw direct, DCPLB misses a call (x100) ", kmiss);
        say("main loop: an empty draw isolated (window, check, join), min cycles ", emin);
        say("main loop: an empty draw isolated, DCPLB misses (x100) ", emiss);
        { /* where kit_draw's misses are: its calls made directly, in supervisor mode, into a list in the window */
            uint32_t wb = 0;
            uint8_t *w = jim_op1_isolate_draw_window(&wb);
            jim_list *wl = (jim_list *)(void *)w;
            const uint32_t m3 = jim_op1_dcache_misses();
            jim_canvas wc = jim_list_canvas(wl, (uint16_t *)(void *)(w + 4096), 16384u, 320, 160);
            kit_draw(drawer_state[KIT], &wc);
            say("main loop: kit_draw direct into a list in the window, DCPLB misses ", jim_op1_dcache_misses() - m3);
        }
#ifdef JIM_TEST_ISOLATE_DUMP /* E236's debugging: the window entries and the last pages the miss handler mapped */
        {
            extern uint32_t jim_op1_dcplb_recent[16];
            c = jim_list_canvas(&frame_list, frame_words, 32768u, 320, 160);
            jim_isolated_draw(&drawers[KIT], drawer_state[KIT], &c);
            for (uint32_t k = 12; k < 16u; k++) {
                say_hex("main loop: after kit_draw isolated, DCPLB_ADDR ", *(volatile uint32_t *)(0xFFE00100u + 4u * k));
                say_hex("main loop: after kit_draw isolated, DCPLB_DATA ", *(volatile uint32_t *)(0xFFE00200u + 4u * k));
            }
            for (uint32_t k = 0; k < 16u; k++) {
                say_hex("main loop: after kit_draw isolated, a page mapped ", jim_op1_dcplb_recent[k]);
            }
        }
#endif
        say("main loop: kit_draw isolated, calls in the frame's list (direct: ", frame_list.calls);
        say("main loop: kit_draw isolated, calls in the frame's list ", calls);
        say("main loop: kit_draw's note recorded (1 yes) ", jim_ui_find("isotest") != 0);
        jim_ui_begin();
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
        say("audio: good's own count of calls ", ((good_state *)homes[GOOD])->calls);
        say("sentinel (0x5EA7 = 24231): ", sentinel);
        if (stamps_audio_total != 0xFFFFFFFFu) {
            say_stamps("audio: the cheapest empty call's stages (cycles)", stamps_audio, stamps_audio[7],
                       stamps_audio[7] + stamps_audio_total);
            stamps_audio_total = 0xFFFFFFFFu;
        }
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
        uint32_t a[1] = { homes[SPIN_MAIN] };
        const uint32_t c0 = jim_op1_cycles();
        (void)run(SPIN_MAIN, (const void *)bad_spin, a, 1, 40000000u, 0);
        say("main loop: bad_spin_main back after cycles ", jim_op1_cycles() - c0);
        say("main loop: its own count of turns ", *(volatile uint32_t *)homes[SPIN_MAIN]);
    } else if (t >= 14000u && stage == SPIN_MAIN) {
        stage = CLOCK;
        jim_hal_log(JIM_LOG_WARN, "isolate", "main loop: bad_clock moves CYCLES on 2^30");
        const uint32_t c0 = jim_op1_cycles();
        uint32_t r = 0;
        const int ok = run(CLOCK, (const void *)bad_clock, 0, 0, 40000000u, &r);
        const uint32_t c1 = jim_op1_cycles();
        say("main loop: bad_clock returned (0 ok) ", (uint32_t)ok);
        say("main loop: bad_clock's value ", r);
        say("main loop: CYCLES moved by (should be small) ", c1 - c0);
    } else if (t >= 15000u && stage == CLOCK) {
        stage = DRAWS;
        static const char *const what[DRAWERS] = { "",
                                                   "main loop: bad_draw_out has the kit write the sentinel for it",
                                                   "main loop: bad_draw_write writes the sentinel while drawing",
                                                   "main loop: bad_list leaves a call of no kind in its list",
                                                   "main loop: bad_image_mmr draws an image whose pixels are SWRST" };
        for (uint32_t k = DRAW_OUT; k < EMPTY_DRAW; k++) {
            jim_hal_log(JIM_LOG_WARN, "isolate", what[k]);
            jim_canvas c = jim_list_canvas(&frame_list, frame_words, 32768u, 320, 160);
            jim_isolated_draw(&drawers[k], drawer_state[k], &c);
            say("  calls it added to the frame's list (0 expected) ", frame_list.calls);
            jim_isolated_draw(&drawers[k], drawer_state[k], &c); /* dead: never entered again */
            say("  again, calls added (0 expected) ", frame_list.calls);
            say("  sentinel (0x5EA7 = 24231): ", sentinel);
        }
        /* the core's own drawing still works after them, and kit_draw isolated too */
        jim_canvas c = jim_list_canvas(&frame_list, frame_words, 32768u, 320, 160);
        jim_isolated_draw(&drawers[KIT], drawer_state[KIT], &c);
        say("main loop: kit_draw isolated after them, calls ", frame_list.calls);
    } else if (t >= 16000u && stage == DRAWS) {
        stage = STACK;
        uint32_t a[1] = { 20000u }, r = 0, want = 0;
        for (uint32_t k = 0; k < a[0]; k++) {
            want += 64u * k + 2016u; /* sum of i + k, i < 64 */
        }
        const uint32_t c0 = jim_op1_cycles();
        const int ok = run(STACK, (const void *)stack_work, a, 1, 40000000u, &r);
        say("main loop: stack_main, 20000 turns on its stack, returned (0 ok) ", (uint32_t)ok);
        say("main loop: stack_main right (1 yes) ", ok == 0 && r == want);
        say("main loop: stack_main took cycles ", jim_op1_cycles() - c0);
    } else if (t >= 17000u && stage == STACK) {
        jim_hal_log(JIM_LOG_WARN, "isolate", "audio path: bad_bus reads 0x04000000, above the SDRAM, and returns");
        window_on_nowhere(BUS_AUDIO);
        stage = BUS_AUDIO;
    } else if (t >= 19000u && stage == BUS_AUDIO) {
        stage = BUS_MAIN;
        jim_hal_log(JIM_LOG_WARN, "isolate", "main loop: bad_bus_main reads 0x04000000 and works on");
        window_on_nowhere(BUS_MAIN);
        uint32_t a[3] = { NOWHERE, 100000u, homes[BUS_MAIN] }, r = 0;
        const uint32_t c0 = jim_op1_cycles();
        const int ok = run(BUS_MAIN, (const void *)bad_bus, a, 3, 40000000u, &r);
        say("main loop: bad_bus_main returned (0: it wasn't stopped) ", (uint32_t)ok);
        say("main loop: bad_bus_main back after cycles ", jim_op1_cycles() - c0);
        say("main loop: turns of its loop after the read, before it was stopped ",
            *(volatile uint32_t *)homes[BUS_MAIN]);
        jim_hal_log(JIM_LOG_INFO, "isolate", "the OS runs on after both bus errors");
    } else if (t >= 21000u && stage == BUS_MAIN) {
        jim_hal_log(JIM_LOG_WARN, "isolate", "audio path: deep_audio recurses to near its 1248-byte stack's end");
        stage = DEEP_AUDIO;
    } else if (t >= 22000u && stage == DEEP_AUDIO) {
        say("audio path: deep_audio right (1 yes) ", deep_audio_ret == deep_want(DEEP_AUDIO_LEVELS));
        jim_hal_log(JIM_LOG_WARN, "isolate", "audio path: bad_deep_audio recurses without end, into its guard page");
        stage = BAD_DEEP_AUDIO;
    } else if (t >= 23000u && stage == BAD_DEEP_AUDIO) {
        stage = DEEP_MAIN;
        say("audio path: bad_deep_audio stopped (1 yes) ", dead[BAD_DEEP_AUDIO] != 0);
        say("audio path: bad_deep_audio's fault in its guard page (1 yes) ",
            ends[BAD_DEEP_AUDIO].addr - GUARD_AUDIO_AT < 4096u);
        jim_hal_log(JIM_LOG_WARN, "isolate", "main loop: deep_main recurses through about 250 KB of its stack");
        uint32_t a[1] = { DEEP_MAIN_LEVELS }, r = 0;
        const int ok = run(DEEP_MAIN, (const void *)deep, a, 1, 40000000u, &r);
        say("main loop: deep_main returned (0 ok) ", (uint32_t)ok);
        say("main loop: deep_main right (1 yes) ", ok == 0 && r == deep_want(DEEP_MAIN_LEVELS));
        jim_hal_log(JIM_LOG_WARN, "isolate", "main loop: bad_deep_main recurses without end, into its guard page");
        a[0] = 0xFFFFFFFFu;
        const uint32_t c0 = jim_op1_cycles();
        const int bad = run(BAD_DEEP_MAIN, (const void *)deep, a, 1, 40000000u, &r);
        say("main loop: bad_deep_main back after cycles ", jim_op1_cycles() - c0);
        say("main loop: bad_deep_main stopped (1 yes) ", bad != 0 && ends[BAD_DEEP_MAIN].status == JIM_OP1_UCALL_FAULT);
        say("main loop: bad_deep_main's fault in its guard page (1 yes) ",
            ends[BAD_DEEP_MAIN].addr - GUARD_MAIN_AT < 4096u);
        say("the guard pages' words unchanged (1 yes) ", guards_whole());
        uint32_t ret = 0;
        say("main loop: good's calls go on after them (0 ok) ",
            (uint32_t)run(EMPTY, (const void *)empty, 0, 0, 40000000u, &ret));
        stage = BAD_DEEP_MAIN;
    } else if (t >= 24000u && stage == BAD_DEEP_MAIN) { /* E379 */
        jim_hal_log(JIM_LOG_WARN, "isolate", "main loop: walk goes round four, then six pages of its own");
        uint32_t got = 0, core = 0, m0 = 0, m1 = 0, m2 = 0, r = 0;
        const uint32_t pages = jim_op1_isolate_take(&domains[WALK], 6u * 4096u, JIM_OP1_TAKE_RUN, &got);
        say("main loop: walk's run, bytes (24576) ", got);
        if (pages && got == 6u * 4096u) {
            jim_op1_isolate_wipe(&domains[WALK], pages, got);
            uint32_t a[3] = { pages, 4u, 1000u };
            jim_op1_dcache_miss_kinds(&core, &m0);
            int ok = run(WALK, (const void *)walk, a, 3, 40000000u, &r);
            jim_op1_dcache_miss_kinds(&core, &m1);
            say("main loop: walk over four pages right (1 yes) ", ok == 0 && r == 1000u * 10u);
            say("main loop: walk over four pages, its misses (4: each page put in once) ", m1 - m0);
            a[1] = 6u;
            ok = run(WALK, (const void *)walk, a, 3, 40000000u, &r);
            jim_op1_dcache_miss_kinds(&core, &m2);
            say("main loop: walk over six pages right (1 yes) ", ok == 0 && r == 1000u * 10u + 1000u * 21u);
            /* the compiler does two turns a pass over the pages: 3000 visits to a page that is out */
            say("main loop: walk over six pages, its misses (about 3000: one each visit to a page) ", m2 - m1);
            jim_hal_log(JIM_LOG_WARN, "isolate", "main loop: bad_neighbour reads one of walk's pages");
            uint32_t b[1] = { pages + 4096u };
            const int bad = run(BAD_NEIGHBOUR, (const void *)peek, b, 1, 40000000u, &r);
            say("main loop: bad_neighbour stopped (1 yes) ",
                bad != 0 && ends[BAD_NEIGHBOUR].status == JIM_OP1_UCALL_FAULT);
            say("main loop: bad_neighbour's fault at walk's page (1 yes) ", ends[BAD_NEIGHBOUR].addr == pages + 4096u);
            a[1] = 4u;
            ok = run(WALK, (const void *)walk, a, 3, 40000000u, &r);
            say("main loop: walk again after it right (1 yes) ", ok == 0 && r == 3000u * 10u);
        }
        stage = DONE;
    }
    report();
}
