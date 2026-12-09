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
 * - bad_clock: moves CYCLES forward 2^30 (user mode may write it: p21-29) and returns; the call must put it back;
 * - bad_draw_out: a draw() that points its canvas's list at the core's sentinel and fills: the kit's own write, made
 *   for it in user mode, lands outside the window and faults (the sentinel checked unchanged);
 * - bad_draw_write: a draw() that writes the sentinel itself while its window is open;
 * - bad_list: a draw() that leaves a call in its list the library never writes (an unknown kind): refused by the
 *   core's check, the module dead, nothing of it in the frame;
 * - bad_image_mmr: a draw() whose image's pixels are an MMR's address (SWRST): refused by the check, never read.
 * Each bad one must be stopped, named in the log, and never entered again; the audio plays on.
 */
#include "jim/hal.h"
#include "jim/isolate.h"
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
enum { GOOD, EMPTY, MMR, WRITE, SPIN_AUDIO, SPIN_MAIN, CLOCK, DRAWS, STACK, MODS };
static const char *const names[MODS] = { "good", "empty", "bad_mmr", "bad_write", "bad_spin", "bad_spin_main",
                                         "bad_clock", "draws", "stack_main" };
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
static jim_op1_domain domains[MODS];
static volatile uint8_t dead[MODS];
static jim_op1_ucall_result ends[MODS];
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
        if (jim_op1_isolate_open(&domains[i], sizeof(good_state) + N * 4u, 0, &got)) {
            jim_hal_log(JIM_LOG_ERROR, "isolate", "no room in the arena");
            return;
        }
    }
    for (uint32_t i = 0; i < DRAWERS; i++) {
        const char *why = 0;
        if (jim_isolate_open(&drawers[i], 0, 0, &why) != 0 ||
            !(drawer_state[i] = jim_isolate_state(&drawers[i], 32u, 32u))) {
            jim_hal_log(JIM_LOG_ERROR, "isolate", why ? why : "a drawing module didn't open");
            return;
        }
    }
    ready = 1;
    jim_hal_log(JIM_LOG_INFO, "isolate", "test on: arena 0x03C00000 and 0x01C00000, DCPLB 13-15 the windows, IVTMR the "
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
    jim_op1_domain *g = &domains[GOOD];
    int32_t *out = (int32_t *)(g->home + 64u);
    uint32_t args[4] = { g->home, (uint32_t)in, (uint32_t)out, N };
    /* Which runs first alternates, so neither is always the one that finds the cache warm. */
    static uint32_t odd;
    odd ^= 1u;
    uint32_t t0, t1, t2;
    if (odd) {
        t0 = jim_op1_cycles();
        good_fails += run(GOOD, (const void *)good_gain, args, 4, 200000u, 0) != 0;
        t1 = jim_op1_cycles();
        (void)good_gain((good_state *)g->home, in, out, N); /* the same, not isolated */
        t2 = jim_op1_cycles();
    } else {
        const uint32_t d0 = jim_op1_cycles();
        (void)good_gain((good_state *)g->home, in, out, N);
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
    if ((s == MMR || s == WRITE || s == SPIN_AUDIO) && !audio_done[s]) {
        audio_done[s] = 1;
        uint32_t a[1] = { s == WRITE ? (uint32_t)&sentinel : domains[s].home };
        const void *fn = s == MMR ? (const void *)bad_mmr : s == WRITE ? (const void *)bad_write : (const void *)bad_spin;
        (void)run(s, fn, a, 1, 200000u, 0);
    }
}

static void report(void)
{
    for (uint32_t i = 0; i < MODS; i++) {
        if (dead[i] == 1) {
            dead[i] = 2;
            char line[96];
            jim_str_copy(line, sizeof line, names[i]);
            jim_str_append(line, sizeof line, ends[i].status == JIM_OP1_UCALL_OVERRUN ? " stopped: overrun"
                                                                                     : " stopped: fault");
            jim_hal_log(JIM_LOG_ERROR, "isolate", line);
            say_hex("  cause ", ends[i].cause);
            say_hex("  pc ", ends[i].pc);
            say_hex("  addr ", ends[i].addr);
            say("sentinel after (0x5EA7 = 24231): ", sentinel);
        }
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
    if (!measured && t >= 1000u) { /* the main loop's calls */
        measured = 1;
        uint32_t min = 0xFFFFFFFFu, sum = 0, dmin = 0xFFFFFFFFu;
        for (int i = 0; i < 1000; i++) {
            uint32_t a = jim_op1_cycles();
            (void)run(EMPTY, (const void *)empty, 0, 0, 40000000u, 0);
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
        say("audio: good's own count of calls ", ((good_state *)domains[GOOD].home)->calls);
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
        uint32_t a[1] = { domains[SPIN_MAIN].home };
        const uint32_t c0 = jim_op1_cycles();
        (void)run(SPIN_MAIN, (const void *)bad_spin, a, 1, 40000000u, 0);
        say("main loop: bad_spin_main back after cycles ", jim_op1_cycles() - c0);
        say("main loop: its own count of turns ", *(volatile uint32_t *)domains[SPIN_MAIN].home);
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
    }
    report();
}
