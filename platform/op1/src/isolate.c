/* Isolated calls (op1_isolate.h, ADR 0019, E220-E224, E234-E236): the arena, the windows, the vectors, a call. The
 * mechanism is isolate_entry.S. */
#include "jim/platform/op1_isolate.h"

#define MMR32(a) (*(volatile uint32_t *)(a))
#define DCPLB_ADDR(n) MMR32(0xFFE00100u + 4u * (n))
#define DCPLB_DATA(n) MMR32(0xFFE00200u + 4u * (n))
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
#define SMALLS 256u /* the first page's first MB, in 4 KB pages: 0 the audio path's context, 1-255 small homes, bulks */
#define FIRST_SMALL 1u
#define MB (1u << 20)
/* The 1 MB pages a home or a bulk may have (E235): the first page's MB 2-3, the second's MB 0-3. MB 1 of the first is
 * the draw window and, in its last 4 KB, the main loop's context page. */
#define BIGS 6u

extern uint32_t jim_op1_dcplb_end, jim_op1_dcplb_arena, jim_op1_dcplb_arena2;
/* crash_entry.S: the arena's 1 KB pages for the core's own accesses outside a window (supervisor writes only) */
uint32_t jim_op1_dcplb_arena_flags = PAGE_1KB | CPLB_L1_CHBL | CPLB_WT | CPLB_DIRTY | CPLB_SUPV_WR | CPLB_USER_RD |
                                     CPLB_VALID;
extern void *jim_op1_ucall_top;
uint32_t jim_op1_ucall(jim_op1_ucall_frame *f);
void jim_op1_tick(void);
void jim_op1_resume14(void);
void jim_op1_resume15(void);

static uint32_t arena, arena2;
static uint32_t small_used[SMALLS / 32u];
static uint8_t big_used[BIGS];
static const jim_op1_domain *current; /* whose windows entries 14-15 hold */
static uint32_t current_ctx;          /* the context page entry 13 holds (0: none) */
static uint32_t current_draw;         /* entry 13 holds the draw window's whole MB with it: DRAW_USER or DRAW_CORE */
#define DRAW_USER 1u /* the drawing call's: the module may write it */
#define DRAW_CORE 2u /* the core's, around the call (E236): one entry for all of it, no user writes */


/* A call in progress, one a level: a level never makes two at once (an isolated module calls no other), so its frame
 * is static, off the caller's stack (the audio path's stack depth, docs/plans/audio-stack.md). The audio path's in L1
 * (every call), the main loop's in SDRAM. */
typedef struct level_t {
    jim_op1_ucall_frame f;
    const jim_op1_domain *d;
    uint32_t ctx, draw;
    volatile uint32_t busy; /* the main loop's read by the audio path's calls */
} level_t;
static level_t audio_level;
static level_t main_level __attribute__((section(".sdram")));

int jim_op1_isolate_on(void)
{
    return arena != 0;
}

static uint32_t from_handler(void)
{
    return (MMR32(0xFFE02108u) & 0x7FC0u) != 0u; /* IPEND: a handler's level (IVG6-14) in service */
}

static uint32_t main_ctx(void)
{
    return arena + 2u * MB - SMALL;
}

static uint32_t context_now(void)
{
    return from_handler() ? arena : main_ctx();
}

/* Entries 12-15 for `d` (or none), the context page `ctx` and, `draw`, the draw window: 12, the arena's supervisor
 * page, dropped first since it may lie in a window now. Entry 13 is the context page alone (4 KB), or with `draw` the
 * whole MB it ends (the draw window below it: E234). Written as the miss handler writes an entry (E156: invalid while
 * its address changes). Interrupts off meanwhile, so a call from the audio path never sees half a set. */
static void install(const jim_op1_domain *d, uint32_t ctx, uint32_t draw)
{
    uint32_t mask;
    __asm__ volatile("CLI %0;" : "=d"(mask));
    current = d;
    current_ctx = ctx;
    current_draw = draw;
    DCPLB_DATA(12) = 0;
    DCPLB_DATA(13) = 0;
    if (ctx) {
        DCPLB_ADDR(13) = draw ? ctx & ~(MB - 1u) : ctx;
        DCPLB_DATA(13) = draw == DRAW_CORE ? PAGE_1MB | (WINDOW & ~CPLB_USER_WR)
                         : draw             ? PAGE_1MB | WINDOW
                                            : PAGE_4KB | WINDOW;
    }
    for (uint32_t k = 0; k < 2u; k++) {
        DCPLB_DATA(14u + k) = 0;
        if (d && d->data[k]) {
            DCPLB_ADDR(14u + k) = d->addr[k];
            DCPLB_DATA(14u + k) = d->data[k];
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

void jim_op1_isolate_init(uint32_t page, uint32_t page2)
{
    if (arena || (page & (4u * MB - 1u)) || page >= 0x04000000u || (page2 & (4u * MB - 1u)) ||
        page2 >= 0x04000000u || page2 == page) {
        return;
    }
    uint32_t mask;
    __asm__ volatile("CLI %0;" : "=d"(mask));
    for (uint32_t n = 12; n < 16u; n++) {
        DCPLB_DATA(n) = 0; /* the rotation filled them (cache.c): its pages come back on their next miss */
    }
    jim_op1_dcplb_end = 12u;
    jim_op1_dcplb_arena = page;
    jim_op1_dcplb_arena2 = page2 ? page2 : 0xFFFFFFFFu;
    for (uint32_t n = 2; n < 12u; n++) { /* E235: a 4 MB page of the rotation's over the second page's goes */
        if ((DCPLB_DATA(n) & CPLB_VALID) && DCPLB_ADDR(n) == page2) {
            DCPLB_DATA(n) = 0;
        }
    }
    TCNTL = 1u; /* TMPWR: powered, stopped (HRM p11-5: TMREN only once TMPWR is set) */
    TSCALE = 0u; /* a count a cycle */
    EVT6 = (uint32_t)jim_op1_tick;
    EVT14 = (uint32_t)jim_op1_resume14;
    EVT15 = (uint32_t)jim_op1_resume15; /* crt0.S's entry to main, used once at start */
    jim_op1_ucall_top = 0;
    audio_level.busy = main_level.busy = 0;
    arena = page;
    arena2 = page2;
    __asm__ volatile("SSYNC; CSYNC; STI %0;" : : "d"(mask));
    small_used[0] = 1u; /* the audio path's context page */
    for (uint32_t b = 0; b < BIGS; b++) {
        big_used[b] = b >= 2u && !arena2; /* no second page: the first's two only */
    }
    clear(page, SMALL); /* through entry 12's pages (supervisor writes) */
    clear(main_ctx(), SMALL);
}

static uint32_t big_at(uint32_t b)
{
    return b < 2u ? arena + (2u + b) * MB : arena2 + (b - 2u) * MB;
}

/* `n` 1 MB pages in a row (1, or 4: the second page whole): the first's index, or -1. */
static int take_bigs(uint32_t n)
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

static int take_small(void)
{
    for (uint32_t i = FIRST_SMALL; i < SMALLS; i++) {
        if (!(small_used[i / 32u] & (1u << (i % 32u)))) {
            small_used[i / 32u] |= 1u << (i % 32u);
            return (int)i;
        }
    }
    return -1;
}

static void give_back(uint32_t addr, uint32_t data)
{
    if (addr - arena < MB) {
        const uint32_t slot = (addr - arena) / SMALL;
        small_used[slot / 32u] &= ~(1u << (slot % 32u));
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

int jim_op1_isolate_open(jim_op1_domain *d, uint32_t home_bytes, uint32_t bulk_bytes, uint32_t *bulk_got)
{
    home_bytes = (home_bytes + 31u) & ~31u;
    bulk_bytes = (bulk_bytes + 31u) & ~31u;
    for (uint32_t k = 0; k < 2u; k++) {
        d->addr[k] = d->data[k] = 0;
    }
    d->home = d->home_bytes = d->bulk = d->bulk_bytes = 0;
    if (bulk_got) {
        *bulk_got = 0;
    }
    if (!arena || home_bytes > MB) {
        return -1;
    }
    if (home_bytes <= SMALL) {
        const int slot = take_small();
        if (slot < 0) {
            return -1;
        }
        d->home = arena + (uint32_t)slot * SMALL;
        d->home_bytes = SMALL;
        d->data[0] = PAGE_4KB | WINDOW;
    } else {
        const int b = take_bigs(1);
        if (b < 0) {
            return -1;
        }
        d->home = big_at((uint32_t)b);
        d->home_bytes = MB;
        d->data[0] = PAGE_1MB | WINDOW;
    }
    d->addr[0] = d->home;
    /* E235: its bulk as asked (none left: less, as the ABI allows): inside a big home if both fit, else a page of its
     * own, the smallest that holds it: 4 KB, 1 MB, or the second page's 4 MB whole. */
    if (bulk_bytes && d->home_bytes == MB && home_bytes + bulk_bytes <= MB) {
        d->bulk = d->home + home_bytes;
        d->bulk_bytes = bulk_bytes;
    } else if (bulk_bytes) {
        int got = -1;
        if (bulk_bytes <= SMALL && (got = take_small()) >= 0) {
            d->bulk = arena + (uint32_t)got * SMALL;
            d->bulk_bytes = bulk_bytes;
            d->data[1] = PAGE_4KB | WINDOW;
        } else if (bulk_bytes > MB && arena2 && take_bigs(4) >= 0) {
            d->bulk = arena2;
            d->bulk_bytes = bulk_bytes < 4u * MB ? bulk_bytes : 4u * MB;
            d->data[1] = PAGE_4MB | WINDOW;
        } else if ((got = take_bigs(1)) >= 0) {
            d->bulk = big_at((uint32_t)got);
            d->bulk_bytes = bulk_bytes < MB ? bulk_bytes : MB;
            d->data[1] = PAGE_1MB | WINDOW;
        }
        d->addr[1] = d->bulk;
    }
    if (bulk_got) {
        *bulk_got = d->bulk_bytes;
    }
    /* Cleared through its own windows (the core may write them: CPLB_SUPV_WR), then the windows as they were. */
    const jim_op1_domain *was = current;
    const uint32_t was_ctx = current_ctx, was_draw = current_draw;
    install(d, was_ctx, 0);
    clear(d->home, d->home_bytes == MB ? home_bytes : SMALL);
    clear(d->bulk, d->bulk_bytes);
    install(was, was_ctx, was_draw);
    return 0;
}

void jim_op1_isolate_close(jim_op1_domain *d)
{
    if (!arena || !d->addr[0]) {
        return;
    }
    if (current == d) {
        install(0, current_ctx, 0);
    }
    for (uint32_t k = 0; k < 2u; k++) {
        if (d->addr[k]) {
            give_back(d->addr[k], d->data[k]);
        }
    }
    d->addr[0] = d->addr[1] = 0;
    d->data[0] = d->data[1] = 0;
}

void *jim_op1_isolate_exchange(const jim_op1_domain *d, uint32_t *bytes)
{
    const int audio = from_handler() != 0;
    if (bytes) {
        *bytes = arena ? SMALL - (audio ? JIM_OP1_STACK_AUDIO : JIM_OP1_STACK_MAIN) : 0u;
    }
    if (!arena) {
        return 0;
    }
    const uint32_t ctx = audio ? arena : main_ctx();
    /* E236: the call's windows put in now, so the core's writes to the exchange (the queue, the buffers) go through
     * them, not through entry 12's 1 KB pages (a miss each, and one of the rotation's lines). Not over a main-loop call
     * the audio path preempted (its windows stay; the exchange is then reached through entry 12 as before). */
    if (!(audio && main_level.busy) && (current != d || current_ctx != ctx || current_draw == DRAW_USER)) {
        install(d, ctx, 0);
    }
    return (void *)ctx;
}

void *jim_op1_isolate_draw_window(uint32_t *bytes)
{
    *bytes = arena ? MB - SMALL : 0u;
    if (!arena) {
        return 0;
    }
    /* E236: the core writes and reads the window around the call through one entry, its whole MB, no user writes
     * (entry 12's 1 KB pages thrashed between the list's head and its words: 1800 misses a call) */
    if (!from_handler() && (current_ctx != main_ctx() || current_draw != DRAW_CORE)) {
        install(current, main_ctx(), DRAW_CORE);
    }
    return (void *)(arena + MB);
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

int jim_op1_writable(const jim_op1_domain *d, uint32_t p, uint32_t bytes)
{
    if (!arena) {
        return 0;
    }
    const uint32_t ctx = context_now();
    return (d && d->home && inside(p, bytes, d->home, d->home + d->home_bytes)) ||
           (d && d->bulk && inside(p, bytes, d->bulk, d->bulk + d->bulk_bytes)) ||
           inside(p, bytes, ctx, ctx + SMALL);
}

static uint32_t finish(level_t *l, uint32_t status, jim_op1_ucall_result *out)
{
    /* E222: the windows stay as they are after a call (the next call of the same module, the audio path's next
     * block, puts in none), unless the audio path preempted a main-loop call still open: its windows back. A drawing
     * call's window is taken back at once (E234: writable only while it draws). Outside a call the core reaches the
     * arena through entry 12 whatever the windows hold. */
    if (l == &audio_level && main_level.busy) {
        if (current != main_level.d || current_ctx != main_level.ctx || current_draw != main_level.draw) {
            install(main_level.d, main_level.ctx, main_level.draw);
        }
    } else if (l->draw) {
        install(l->d, l->ctx, DRAW_CORE); /* the module's writes over; the core's check reads it through one entry */
    }
    l->busy = 0;
    if (out) {
        out->status = status;
        out->ret = l->f.ret;
        out->cause = l->f.cause;
        out->pc = l->f.pc;
        out->addr = l->f.addr;
        out->dstatus = l->f.dstatus;
        out->elapsed = l->f.elapsed;
        out->gates = 0;
        out->levels = l->f.levels;
        out->context = l->ctx;
    }
    return status;
}

uint32_t jim_op1_isolate_call(const jim_op1_domain *d, uint32_t fn, const uint32_t *args, uint32_t nargs,
                              uint32_t budget, uint32_t flags, jim_op1_ucall_result *out)
{
    const uint32_t ctx = context_now();
    level_t *l = ctx == arena ? &audio_level : &main_level;
    const uint32_t draw = l == &main_level && (flags & JIM_OP1_DRAW) ? DRAW_USER : 0u; /* the main loop's only */
    if (l->busy) {
        if (out) {
            out->status = JIM_OP1_UCALL_REFUSED;
            out->elapsed = out->gates = out->levels = out->context = 0;
        }
        return JIM_OP1_UCALL_REFUSED;
    }
    l->f.fn = fn;
    for (uint32_t i = 0; i < 6u; i++) {
        l->f.args[i] = i < nargs ? args[i] : 0u;
    }
    l->f.usp = ctx + SMALL - 24u; /* 12 bytes for the callee, 3 arguments */
    l->f.budget = budget ? budget : 1u;
    l->f.resume = 0;
    l->d = d;
    l->ctx = ctx;
    l->draw = draw;
    __asm__ volatile("" : : : "memory"); /* its domain set before the audio path can see it open */
    l->busy = 1;
    if (current != d || current_ctx != ctx || current_draw != draw) {
        install(d, ctx, draw);
    }
    return finish(l, jim_op1_ucall(&l->f), out);
}
