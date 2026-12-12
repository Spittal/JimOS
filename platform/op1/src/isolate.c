/* Isolated calls (op1_isolate.h, ADR 0019, E220-E224, E234-E236): the arena, the windows, the vectors, a call. The
 * mechanism is isolate_entry.S. */
#include "jim/platform/op1_isolate.h"

#include <stddef.h>

_Static_assert(JIM_OP1_PAGES == 6u && JIM_OP1_WINDOWS == 4u && offsetof(jim_op1_domain, data) == 16 &&
                   offsetof(jim_op1_domain, next) == 32 && offsetof(jim_op1_domain, page) == 36 &&
                   sizeof(jim_op1_page) == 16,
               "crash_entry.S reads a domain by these offsets (.Lmiss_page, JIM_OP1_PAGES_ASM)");

#define MMR32(a) (*(volatile uint32_t *)(a))
#define DCPLB_ADDR(n) MMR32(0xFFE00100u + 4u * (n))
#define DCPLB_DATA(n) MMR32(0xFFE00200u + 4u * (n))
#define EVT5 MMR32(0xFFE02014u)  /* IVHW, the hardware error (PRM rev 2.2 pp. 4-71 to 4-73): E251 */
#define EVT6 MMR32(0xFFE02018u)  /* IVTMR, the core timer (PRM rev 2.2 p4-45; HRM rev 1.2 ch. 11) */
#define EVT14 MMR32(0xFFE02038u)
#define EVT15 MMR32(0xFFE0203Cu)
#define TCNTL MMR32(0xFFE03000u) /* HRM rev 1.2 pp. 11-5 to 11-7, A-35 */
#define TSCALE MMR32(0xFFE03008u)

/* DCPLB data bits (PRM rev 2.2 p6-63, Figure 6-24) */
#define CPLB_VALID 0x00000001u
#define CPLB_USER_RD 0x00000004u
#define CPLB_USER_WR 0x00000008u
#define CPLB_SUPV_WR 0x00000010u
#define CPLB_DIRTY 0x00000080u
#define CPLB_L1_CHBL 0x00001000u
#define CPLB_WT 0x00004000u
#define PAGE_1KB 0x00000000u
#define PAGE_4KB 0x00010000u
#define PAGE_1MB 0x00020000u
#define PAGE_4MB 0x00030000u
/* A module's windows: write-back (PRM rev 2.2 p6-40), as the core's own page (cache.c, E171). The cache is physically
 * tagged, so lines stay right across window switches; no DMA reaches the arena. E220: write-through cost good_gain's
 * 128 stores about 2000 cycles a call. */
#define WINDOW (CPLB_L1_CHBL | CPLB_DIRTY | CPLB_SUPV_WR | CPLB_USER_WR | CPLB_USER_RD | CPLB_VALID)

#define SMALL 4096u
#define SMALLS 256u /* the first page's first MB, in 4 KB pages: 1 the audio path's context, 2-254 a module's small pages */
#define FIRST_SMALL 2u
#define LAST_SMALL 254u
/* E331: the guards, never anyone's page, never in a window: page 0 below the audio path's context, page 255 below the
 * main loop's (MB 1). A user stack run past its bottom reaches one: a miss outside the module's own pages, its fault
 * (crash_entry.S's .Lmiss_page), never a write to anything. */
#define GUARD_AUDIO 0u
#define AUDIO_CTX 1u
#define GUARD_MAIN 255u
#define MB (1u << 20)
/* The data CPLB entries (op1_isolate.h): the rotation's end at VIEW. crash_entry.S writes the same numbers. */
#define VIEW 10u    /* the core's own 1 KB page of the arena */
#define CONTEXT 11u /* the call's context */
#define WINDOWS 12u /* the first of the module's JIM_OP1_WINDOWS */
/* The 1 MB pages a module may have (E235): the first page's MB 2-3, the second's MB 0-3. MB 1 of the first is the main
 * loop's context: its stack, its exchange and the draw window (E331). */
#define BIGS 6u
/* Small pages in a row as one piece of a module's memory (E254, E267): a window holds one of them at a time, so a
 * call that touches a fifth page of its memory takes a miss (crash_entry.S, about 180 cycles: E267). At most RUN_MAX; a
 * need of RUN_PREFER pages or fewer takes them rather than a 1 MB page. */
#define RUN_MAX 16u
#ifndef RUN_PREFER
#define RUN_PREFER 4u
#endif

/* Main loop only, rare: in SDRAM through the instruction cache (op1.ld's .text.unlikely), not in L1. */
#define COLD __attribute__((cold))

extern uint32_t jim_op1_dcplb_end, jim_op1_dcplb_arena, jim_op1_dcplb_arena2;
/* crash_entry.S: the arena's 1 KB pages for the core's own accesses outside a window (supervisor writes only) */
uint32_t jim_op1_dcplb_arena_flags = PAGE_1KB | CPLB_L1_CHBL | CPLB_WT | CPLB_DIRTY | CPLB_SUPV_WR | CPLB_USER_RD |
                                     CPLB_VALID;
extern void *jim_op1_ucall_top;
uint32_t jim_op1_ucall(jim_op1_ucall_frame *f);
void jim_op1_tick(void);
void jim_op1_hwerr(void);
void jim_op1_resume14(void);
void jim_op1_resume15(void);

static uint32_t arena, arena2;
static uint32_t small_used[SMALLS / 32u];
static uint8_t big_used[BIGS];
/* Whose windows entries 12-15 hold. crash_entry.S reads it (L1 bank A: never itself a miss; the domain it points at is
 * in the core's write-back page, locked in entry 1): a user-mode miss inside one of its pages puts that page in. */
jim_op1_domain *jim_op1_domain_now;
#define current jim_op1_domain_now
/* E286: [lo, hi), the 4 MB pages lent to the domain whose call is being made (0, 0: none): the rotation's entries for
 * them carry CPLB_USER_WR, and only they. crash_entry.S reads it (L1 bank A) when it maps one of the rotation's
 * pages. */
uint32_t jim_op1_lent[2];
static uint32_t current_ctx;          /* the context entry 11 holds (0: none) */


/* A call in progress, one a level: a level never makes two at once (an isolated module calls no other), so its frame
 * is static, off the caller's stack (the audio path's stack depth, docs/plans/audio-stack.md). The audio path's in L1
 * (every call), the main loop's in SDRAM. */
typedef struct level_t {
    jim_op1_ucall_frame f;
    jim_op1_domain *d;
    uint32_t ctx;
    volatile uint32_t busy; /* the main loop's read by the audio path's calls */
} level_t;
static level_t audio_level;
static level_t main_level __attribute__((section(".sdram")));

/* E253 (isolate_test.c): the frame of the last call from the audio path or the main loop, for its stamps. */
const jim_op1_ucall_frame *jim_op1_isolate_frame(int audio);
COLD const jim_op1_ucall_frame *jim_op1_isolate_frame(int audio)
{
    return audio ? &audio_level.f : &main_level.f;
}

int jim_op1_isolate_on(void)
{
    return arena != 0;
}

static uint32_t from_handler(void)
{
    return (MMR32(0xFFE02108u) & 0x7FC0u) != 0u; /* IPEND: a handler's level (IVG6-14) in service */
}

/* E331: the contexts. The audio path's is small page 1, 4 KB: its user stack at the bottom (JIM_OP1_STACK_AUDIO), the
 * exchange above it. The main loop's is the first arena page's MB 1: its stack at the bottom (JIM_OP1_STACK_MAIN), its
 * exchange (JIM_OP1_EXCHANGE_MAIN), then the draw window. Below each, a guard page. */
static uint32_t audio_ctx(void)
{
    return arena + AUDIO_CTX * SMALL;
}

static uint32_t main_ctx(void)
{
    return arena + MB;
}

static uint32_t context_now(void)
{
    return from_handler() ? audio_ctx() : main_ctx();
}

/* Entries 10-15 for `d` (or none) and the context `ctx`: 10, the arena's supervisor page, dropped first since it may lie
 * in a window now. Entries 12-15 are the four pages of `d` its calls last used (E252, E379: crash_entry.S puts another
 * of its pages in when a call touches it, and writes d->addr, d->data). Entry 11 is the context: the audio path's page (4 KB),
 * or the main loop's whole MB (E331: its stack, its exchange and the draw window; E234, E236: one entry for all of it).
 * Written as the miss handler writes an entry (E156: invalid while its address changes). Interrupts off meanwhile, so
 * a call from the audio path never sees half a set. */
static void install(jim_op1_domain *d, uint32_t ctx)
{
    uint32_t mask;
    __asm__ volatile("CLI %0;" : "=d"(mask));
    current = d;
    current_ctx = ctx;
    DCPLB_DATA(VIEW) = 0;
    DCPLB_DATA(CONTEXT) = 0;
    if (ctx) {
        DCPLB_ADDR(CONTEXT) = ctx;
        DCPLB_DATA(CONTEXT) = (ctx == main_ctx() ? PAGE_1MB : PAGE_4KB) | WINDOW;
    }
    for (uint32_t k = 0; k < JIM_OP1_WINDOWS; k++) {
        DCPLB_DATA(WINDOWS + k) = 0;
        if (d && d->data[k]) {
            DCPLB_ADDR(WINDOWS + k) = d->addr[k];
            DCPLB_DATA(WINDOWS + k) = d->data[k];
        }
    }
    __asm__ volatile("SSYNC; CSYNC; STI %0;" : : "d"(mask));
}

/* E286: the rotation's entries (2-9, 4 MB pages: cache.c) user-writable for [lo, hi) and no other page. Only the
 * permission bit of a valid entry changes, its address never (no two entries can come to overlap: PRM rev 2.2 p6-54);
 * written with interrupts off and synchronised as install() does (E156). The supervisor's own accesses don't depend
 * on the bit (CPLB_SUPV_WR stays), and the stack and this code are in L1 (entry 0, the instruction CPLBs). A call
 * of a domain that is lent nothing, after another of the same kind, returns at once: two compares. In L1 (the audio
 * path's calls), so compiled for size: unrolled it was 598 bytes of L1's code. */
__attribute__((noinline, optimize("Os"))) static void lend_set(uint32_t lo, uint32_t hi)
{
    if (jim_op1_lent[0] == lo && jim_op1_lent[1] == hi) {
        return;
    }
    uint32_t mask;
    __asm__ volatile("CLI %0;" : "=d"(mask));
    jim_op1_lent[0] = lo;
    jim_op1_lent[1] = hi;
    for (uint32_t n = 2; n < VIEW; n++) {
        const uint32_t data = DCPLB_DATA(n);
        if (!(data & CPLB_VALID)) {
            continue;
        }
        const uint32_t want = DCPLB_ADDR(n) - lo < hi - lo ? data | CPLB_USER_WR : data & ~CPLB_USER_WR;
        if (want != data) {
            DCPLB_DATA(n) = want;
        }
    }
    __asm__ volatile("SSYNC; CSYNC; STI %0;" : : "d"(mask));
}

static void clear(uint32_t from, uint32_t bytes)
{
    for (uint32_t a = from; a < from + bytes; a += 4u) {
        *(volatile uint32_t *)a = 0;
    }
}

COLD void jim_op1_isolate_init(uint32_t page, uint32_t page2)
{
    if (arena || (page & (4u * MB - 1u)) || page >= 0x04000000u || (page2 & (4u * MB - 1u)) ||
        page2 >= 0x04000000u || page2 == page) {
        return;
    }
    uint32_t mask;
    __asm__ volatile("CLI %0;" : "=d"(mask));
    for (uint32_t n = VIEW; n < 16u; n++) {
        DCPLB_DATA(n) = 0; /* the rotation filled them (cache.c): its pages come back on their next miss */
    }
    jim_op1_dcplb_end = VIEW;
    jim_op1_dcplb_arena = page;
    jim_op1_dcplb_arena2 = page2 ? page2 : 0xFFFFFFFFu;
    for (uint32_t n = 2; n < VIEW; n++) { /* E235: a 4 MB page of the rotation's over the second page's goes */
        if ((DCPLB_DATA(n) & CPLB_VALID) && DCPLB_ADDR(n) == page2) {
            DCPLB_DATA(n) = 0;
        }
    }
    TCNTL = 1u; /* TMPWR: powered, stopped (HRM p11-5: TMREN only once TMPWR is set) */
    TSCALE = 0u; /* a count a cycle */
    EVT5 = (uint32_t)jim_op1_hwerr; /* E251: a module's bus error ends its call; any other goes on to crash.c's entry */
    EVT6 = (uint32_t)jim_op1_tick;
    EVT14 = (uint32_t)jim_op1_resume14;
    EVT15 = (uint32_t)jim_op1_resume15; /* crt0.S's entry to main, used once at start */
    jim_op1_ucall_top = 0;
    audio_level.busy = main_level.busy = 0;
    arena = page;
    arena2 = page2;
    __asm__ volatile("SSYNC; CSYNC; STI %0;" : : "d"(mask));
    small_used[GUARD_AUDIO / 32u] |= 1u << (GUARD_AUDIO % 32u); /* E331: never given */
    small_used[AUDIO_CTX / 32u] |= 1u << (AUDIO_CTX % 32u);
    small_used[GUARD_MAIN / 32u] |= 1u << (GUARD_MAIN % 32u);
    for (uint32_t b = 0; b < BIGS; b++) {
        big_used[b] = b >= 2u && !arena2; /* no second page: the first's two only */
    }
    clear(audio_ctx(), SMALL); /* through entry 10's pages (supervisor writes) */
    clear(main_ctx() + JIM_OP1_STACK_MAIN, JIM_OP1_EXCHANGE_MAIN);
}

COLD static uint32_t big_at(uint32_t b)
{
    return b < 2u ? arena + (2u + b) * MB : arena2 + (b - 2u) * MB;
}

/* `n` 1 MB pages in a row (1, or 4: the second page whole): the first's index, or -1. */
COLD static int take_bigs(uint32_t n)
{
    if (n == 4u) {
        for (uint32_t b = 2; b < BIGS; b++) {
            if (big_used[b]) {
                return -1;
            }
        }
        for (uint32_t b = 2; b < BIGS; b++) {
            big_used[b] = 1;
        }
        return 2;
    }
    for (uint32_t b = 0; b < BIGS; b++) {
        if (!big_used[b]) {
            big_used[b] = 1;
            return (int)b;
        }
    }
    return -1;
}

COLD static int take_small(void)
{
    for (uint32_t i = FIRST_SMALL; i <= LAST_SMALL; i++) {
        if (!(small_used[i / 32u] & (1u << (i % 32u)))) {
            small_used[i / 32u] |= 1u << (i % 32u);
            return (int)i;
        }
    }
    return -1;
}

/* E254: `n` small pages in a row: the first's index, or -1. */
COLD static int take_smalls(uint32_t n)
{
    uint32_t run = 0;
    for (uint32_t i = FIRST_SMALL; i <= LAST_SMALL; i++) {
        run = small_used[i / 32u] & (1u << (i % 32u)) ? 0u : run + 1u;
        if (run == n) {
            for (uint32_t k = i + 1u - n; k <= i; k++) {
                small_used[k / 32u] |= 1u << (k % 32u);
            }
            return (int)(i + 1u - n);
        }
    }
    return -1;
}

COLD static void give_back(uint32_t addr, uint32_t data, uint32_t bytes)
{
    if (addr - arena < MB) {
        for (uint32_t slot = (addr - arena) / SMALL; bytes; slot++, bytes -= SMALL) {
            small_used[slot / 32u] &= ~(1u << (slot % 32u));
        }
    } else if ((data & PAGE_4MB) == PAGE_4MB) {
        for (uint32_t b = 2; b < BIGS; b++) {
            big_used[b] = 0;
        }
    } else {
        for (uint32_t b = 0; b < BIGS; b++) {
            if (big_at(b) == addr) {
                big_used[b] = 0;
            }
        }
    }
}

/* ---- a domain's pages (E252) ---- */

COLD void jim_op1_isolate_open(jim_op1_domain *d)
{
    uint32_t *w = (uint32_t *)d;
    for (uint32_t i = 0; i < sizeof *d / 4u; i++) {
        w[i] = 0;
    }
}

/* A domain's table changes with interrupts off: the audio path's calls and the miss handler read it. */
COLD uint32_t jim_op1_isolate_take(jim_op1_domain *d, uint32_t bytes, uint32_t flags, uint32_t *got)
{
    *got = 0;
    jim_op1_page *p = 0;
    for (uint32_t i = 0; i < JIM_OP1_PAGES && !p; i++) {
        p = d->page[i].end ? 0 : &d->page[i];
    }
    if (!arena || !p || !bytes) {
        return 0;
    }
    uint32_t at = 0, size = 0, data = 0;
    int n = -1;
    /* The 4 MB page for what a 1 MB page would cut by a third or more; a little over 1 MB (a sampler's 6 s) gets 1 MB
     * and keeps the other three for other modules. */
    const uint32_t run = (bytes + SMALL - 1u) / SMALL;
    if (bytes > SMALL && run <= ((flags & JIM_OP1_TAKE_RUN) ? RUN_MAX : RUN_PREFER) && (n = take_smalls(run)) >= 0) {
        /* E254: several small pages, each put in as it is touched: a module's static data (up to 64 KB); E267: and
         * anything up to 16 KB (an analyser's ring: eq's 12 KB, fwfft's 13 KB), which used to take a whole 1 MB page */
        at = arena + (uint32_t)n * SMALL;
        size = run * SMALL;
        data = PAGE_4KB | WINDOW;
    } else if (bytes > MB + MB / 2u && arena2 && take_bigs(4) >= 0) {
        at = arena2;
        size = 4u * MB;
        data = PAGE_4MB | WINDOW;
    } else if (bytes > SMALL && (n = take_bigs(1)) >= 0) {
        at = big_at((uint32_t)n);
        size = MB;
        data = PAGE_1MB | WINDOW;
    } else if (bytes > SMALL && (n = take_smalls(run < RUN_MAX ? run : RUN_MAX)) >= 0) {
        /* E267: no 1 MB page free: up to 64 KB in small pages (a miss for each one a call touches beyond two), which
         * holds all of a bulk up to that size, and sixteen times the single page a larger one used to be left with */
        at = arena + (uint32_t)n * SMALL;
        size = (run < RUN_MAX ? run : RUN_MAX) * SMALL;
        data = PAGE_4KB | WINDOW;
    } else if ((n = take_small()) >= 0) { /* a small need, or no big page left: less, if the caller can do with it */
        at = arena + (uint32_t)n * SMALL;
        size = SMALL;
        data = PAGE_4KB | WINDOW;
    } else {
        return 0;
    }
    uint32_t mask;
    __asm__ volatile("CLI %0;" : "=d"(mask));
    p->start = at;
    p->mask = ~((data & PAGE_4MB) == PAGE_4KB ? SMALL - 1u : size - 1u);
    p->data = data;
    p->end = at + size;
    __asm__ volatile("STI %0;" : : "d"(mask));
    *got = size;
    return at;
}

COLD void jim_op1_isolate_give(jim_op1_domain *d, uint32_t page)
{
    for (uint32_t i = 0; i < JIM_OP1_PAGES; i++) {
        jim_op1_page *p = &d->page[i];
        if (!p->end || p->start != page) {
            continue;
        }
        uint32_t mask;
        __asm__ volatile("CLI %0;" : "=d"(mask));
        const uint32_t data = p->data, bytes = p->end - p->start;
        p->start = p->end = 0;
        int was = 0;
        for (uint32_t k = 0; k < JIM_OP1_WINDOWS; k++) {
            if (d->data[k] && d->addr[k] - page < bytes) {
                d->addr[k] = d->data[k] = 0;
                was = 1;
            }
        }
        __asm__ volatile("STI %0;" : : "d"(mask));
        if (was && current == d) {
            install(d, current_ctx); /* its window out of the entries too */
        }
        give_back(page, data, bytes);
        return;
    }
}

/* E286. What may be lent: whole 4 MB pages of the bulk (below the arena's second page) or of .slow's last 8 MB (above
 * everything the image, the RAM-run loader and disk mode use: op1.ld), never a page with anything of the core's in it
 * (the write-back page, .persist, the code) and never the arena. */
COLD uint32_t jim_op1_isolate_lend(jim_op1_domain *d, uint32_t base, uint32_t bytes, uint32_t *got)
{
    *got = 0;
    const uint32_t was_lo = d->lent_lo, was_hi = d->lent_hi;
    uint32_t lo = 0, hi = 0;
    if (arena && base && bytes && base < 0x04000000u && bytes <= 0x04000000u - base) {
        lo = (base + 4u * MB - 1u) & ~(4u * MB - 1u);
        hi = (base + bytes) & ~(4u * MB - 1u);
        const uint32_t low_end = arena2 && arena2 < 0x02000000u ? arena2 : 0x02000000u;
        const uint32_t high_end = arena > 0x03400000u ? arena : 0x03400000u;
        if (hi <= lo || !((lo >= 4u * MB && hi <= low_end) || (lo >= 0x03400000u && hi <= high_end))) {
            lo = hi = 0;
        }
    }
    uint32_t mask;
    __asm__ volatile("CLI %0;" : "=d"(mask));
    d->lent_lo = lo;
    d->lent_hi = hi;
    __asm__ volatile("STI %0;" : : "d"(mask));
    if (jim_op1_lent[0] == was_lo && jim_op1_lent[1] == was_hi && was_hi) {
        lend_set(0, 0); /* what it had is no longer anyone's to write: its next call puts the new piece in */
    }
    *got = hi - lo;
    return lo;
}

COLD void jim_op1_isolate_close(jim_op1_domain *d)
{
    if (!arena) {
        return;
    }
    uint32_t none = 0;
    (void)jim_op1_isolate_lend(d, 0, 0, &none);
    if (current == d) {
        install(0, current_ctx);
    }
    for (uint32_t i = 0; i < JIM_OP1_PAGES; i++) {
        if (d->page[i].end) {
            jim_op1_isolate_give(d, d->page[i].start);
        }
    }
}

/* [p, p + bytes) of one of its pages cleared through its own window (write-back, one entry), not through entry 10's
 * 1 KB write-through pages: a 1 MB bulk in milliseconds. The windows as they were after. */
COLD void jim_op1_isolate_wipe(jim_op1_domain *d, uint32_t p, uint32_t bytes)
{
    for (uint32_t i = 0; i < JIM_OP1_PAGES; i++) {
        const jim_op1_page *g = &d->page[i];
        if (!g->end || p < g->start || p > g->end || bytes > g->end - p) {
            continue;
        }
        if (from_handler() || main_level.busy || bytes < 4096u || (~g->mask + 1u) != g->end - g->start) {
            clear(p, bytes); /* through entry 10 */
            return;
        }
        uint32_t mask;
        __asm__ volatile("CLI %0;" : "=d"(mask));
        uint32_t k = d->next;
        for (uint32_t w = 0; w < JIM_OP1_WINDOWS; w++) {
            if (d->data[w] && d->addr[w] == g->start) {
                k = w;
            }
        }
        d->addr[k] = g->start;
        d->data[k] = g->data;
        d->next = (k + 1u) & (JIM_OP1_WINDOWS - 1u);
        __asm__ volatile("STI %0;" : : "d"(mask));
        jim_op1_domain *was = current;
        const uint32_t was_ctx = current_ctx;
        install(d, was_ctx);
        clear(p, bytes);
        install(was, was_ctx);
        return;
    }
}

void *jim_op1_isolate_exchange(jim_op1_domain *d, uint32_t *bytes)
{
    const int audio = from_handler() != 0;
    if (bytes) {
        *bytes = arena ? (audio ? SMALL - JIM_OP1_STACK_AUDIO : JIM_OP1_EXCHANGE_MAIN) : 0u;
    }
    if (!arena) {
        return 0;
    }
    const uint32_t ctx = audio ? audio_ctx() : main_ctx();
    /* E236: the call's windows put in now, so the core's writes to the exchange (the queue, the buffers) go through
     * them, not through entry 10's 1 KB pages (a miss each, and one of the rotation's lines). Not over a main-loop call
     * the audio path preempted (its windows stay; the exchange is then reached through entry 10 as before). */
    if (!(audio && main_level.busy) && (current != d || current_ctx != ctx)) {
        install(d, ctx);
    }
    return (void *)(ctx + (audio ? JIM_OP1_STACK_AUDIO : JIM_OP1_STACK_MAIN)); /* E331: above the stack */
}

void *jim_op1_isolate_draw_window(uint32_t *bytes)
{
    const uint32_t below = JIM_OP1_STACK_MAIN + JIM_OP1_EXCHANGE_MAIN;
    *bytes = arena ? MB - below : 0u;
    if (!arena) {
        return 0;
    }
    /* E236: the core writes and reads the window around the call through one entry, its whole MB (entry 10's 1 KB
     * pages thrashed between the list's head and its words: 1800 misses a call). E331: user-writable, as in every
     * main-loop call; no user code runs outside one. */
    if (!from_handler() && current_ctx != main_ctx()) {
        install(current, main_ctx());
    }
    return (void *)(main_ctx() + below);
}

static int inside(uint32_t p, uint32_t bytes, uint32_t lo, uint32_t hi)
{
    return p >= lo && p <= hi && bytes <= hi - p;
}

int jim_op1_readable(uint32_t p, uint32_t bytes)
{
    return inside(p, bytes, 0x00000000u, 0x04000000u) ||  /* SDRAM, 64 MB (ADR 0009) */
           inside(p, bytes, 0xFF800000u, 0xFF808000u) ||  /* L1 data bank A and A2 */
           inside(p, bytes, 0xFF900000u, 0xFF908000u) ||  /* bank B and B2 */
           inside(p, bytes, 0xFFB00000u, 0xFFB01000u);    /* the scratchpad (HRM rev 1.2 Fig. 2-1's memory map) */
}

COLD int jim_op1_writable(const jim_op1_domain *d, uint32_t p, uint32_t bytes)
{
    if (!arena) {
        return 0;
    }
    const uint32_t ctx = context_now();
    for (uint32_t i = 0; d && i < JIM_OP1_PAGES; i++) {
        if (d->page[i].end && inside(p, bytes, d->page[i].start, d->page[i].end)) {
            return 1;
        }
    }
    if (d && d->lent_hi && inside(p, bytes, d->lent_lo, d->lent_hi)) {
        return 1;
    }
    return inside(p, bytes, ctx, ctx + (ctx == main_ctx() ? JIM_OP1_STACK_MAIN + JIM_OP1_EXCHANGE_MAIN : SMALL));
}

static uint32_t finish(level_t *l, uint32_t status, jim_op1_ucall_result *out)
{
    /* E222: the windows stay as they are after a call (the next call of the same module, the audio path's next
     * block, puts in none), unless the audio path preempted a main-loop call still open: its windows back. A drawing
     * call's window is taken back at once (E234: writable only while it draws). Outside a call the core reaches the
     * arena through entry 10 whatever the windows hold. */
    if (l == &audio_level && main_level.busy) {
        if (current != main_level.d || current_ctx != main_level.ctx) {
            install(main_level.d, main_level.ctx);
        }
        lend_set(main_level.d->lent_lo, main_level.d->lent_hi); /* E286: and what it is lent */
    }
    l->busy = 0;
    if (out) {
        out->status = status;
        out->ret = l->f.ret;
        out->elapsed = l->f.elapsed;
        out->gates = 0;
        if (status != JIM_OP1_UCALL_RETURNED) { /* E253: the rest only for a call that ended otherwise */
            out->cause = l->f.cause;
            out->pc = l->f.pc;
            out->addr = l->f.addr;
            out->dstatus = l->f.dstatus;
            out->levels = l->f.levels;
            out->context = l->ctx;
        }
    }
    return status;
}

uint32_t jim_op1_isolate_call(jim_op1_domain *d, uint32_t fn, const uint32_t *args, uint32_t nargs,
                              uint32_t budget, uint32_t flags, jim_op1_ucall_result *out)
{
    const uint32_t ctx = context_now();
    level_t *l = ctx == audio_ctx() ? &audio_level : &main_level;
    (void)flags; /* E331: a drawing call's window is in the main loop's context, which every main-loop call has */
    if (l->busy) {
        if (out) {
            out->status = JIM_OP1_UCALL_REFUSED;
            out->elapsed = out->gates = out->levels = out->context = 0;
        }
        return JIM_OP1_UCALL_REFUSED;
    }
    l->f.fn = fn;
    for (uint32_t i = 0; i < nargs; i++) { /* E253: the arguments it has; the others are whatever they were */
        l->f.args[i] = args[i];
    }
    /* E331: its stack's top, less the call's own frame (12 bytes for the callee, 3 arguments). The stack runs down to
     * the context's start, the guard page below it. */
    l->f.usp = ctx + (l == &audio_level ? JIM_OP1_STACK_AUDIO : JIM_OP1_STACK_MAIN) - JIM_OP1_CALL_FRAME;
    l->f.budget = budget ? budget : 1u;
    l->f.resume = 0;
    l->d = d;
    l->ctx = ctx;
    __asm__ volatile("" : : : "memory"); /* its domain set before the audio path can see it open */
    l->busy = 1;
    if (current != d || current_ctx != ctx) {
        install(d, ctx);
    }
    /* E286: what this domain is lent, writable for this call; what the last call's domain was lent, no longer. It
     * stays so after the call (as the windows do): nothing runs in user mode until the next call, which sets its own. */
    lend_set(d->lent_lo, d->lent_hi);
    return finish(l, jim_op1_ucall(&l->f), out);
}
