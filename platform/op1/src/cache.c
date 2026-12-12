/* The instruction cache (op1_cache.h, E95). */
#include "jim/platform/op1_cache.h"

#define IMEM_CONTROL (*(volatile uint32_t *)0xFFE01004u)
#define DMEM_CONTROL (*(volatile uint32_t *)0xFFE00004u) /* PRM rev 2.2 p6-29 */
#define DCPLB_ADDR(n) (*(volatile uint32_t *)(0xFFE00100u + 4u * (n)))
#define DCPLB_DATA(n) (*(volatile uint32_t *)(0xFFE00200u + 4u * (n)))
#define ICPLB_ADDR(n) (*(volatile uint32_t *)(0xFFE01100u + 4u * (n)))
#define ICPLB_DATA(n) (*(volatile uint32_t *)(0xFFE01200u + 4u * (n)))
#define ICPLBS 16u

#define IMEM_RESET 0x00000001u /* as every boot finds it (E88: "l1: imem 00000001") */
#define ENICPLB 0x00000002u
#define IMC 0x00000004u /* the upper 16 KB a cache */

/* CPLB data bits, as TE-BOOT writes them (E88's trace) */
#define CPLB_VALID 0x00000001u
#define CPLB_LOCK 0x00000002u
#define CPLB_USER_RD 0x00000004u
#define CPLB_L1_CHBL 0x00001000u /* cacheable */
#define PAGE_1MB 0x00020000u
#define PAGE_4MB 0x00030000u
/* E156: data CPLB bits (PRM rev 2.2 p6-63, Figure 6-24) */
#define CPLB_USER_WR 0x00000008u
#define CPLB_SUPV_WR 0x00000010u
#define CPLB_DIRTY 0x00000080u /* set: a store to the page is never a protection exception */
#define CPLB_L1SRAM 0x00000020u /* E220: bit 5 (p6-63, Figure 6-24) */
#define CPLB_WT 0x00004000u    /* write-through */
#define DMEM_RESET 0x00001001u /* as every boot finds it ("l1: dmem 00001001") */
#define DMEM_CACHE 0x0000101Bu /* the stock application's (E11): ENDCPLB, DMC 10 (bank A's upper 16 KB a cache) */
#define DMC_MASK 0x0000000Cu
#define LINE 32u
#define CACHE_BYTES 16384u
#define WB_PAGE 0x02000000u                /* E171: the core's SDRAM page, write-back (jim_op1_dcache_on) */
extern const char __sdram_used_end[]; /* op1.ld: its used part's end */

/* The code in SDRAM (op1.ld): one 4 MB page from 0, cacheable. */
extern const char __text_sdram_start[], __text_sdram_end[];

/* TE-BOOT's own map (its menu path, E88's op1emu trace), entry for entry: L1 code, the async memory banks, and every
 * 4 MB of SDRAM to 0x02FFFFFF, cacheable: the configuration TE's own code runs with. (E95 tried a narrower one, L1
 * and .text_sdram's page only; the map turned out not to matter to the hang path's trouble.) */
static const uint32_t map_addr[ICPLBS] = {
    0xFFA00000u, 0x20200000u, 0x20100000u, 0x20000000u, 0x00000000u, 0x00400000u, 0x00800000u, 0x00C00000u,
    0x01000000u, 0x01400000u, 0x01800000u, 0x01C00000u, 0x02000000u, 0x02400000u, 0x02800000u, 0x02C00000u,
};
static const uint32_t map_data[ICPLBS] = {
    /* E220: L1 code readable in user mode too (TE-BOOT's 0x20003 has no CPLB_USER_RD), so an isolated module (ADR 0019)
     * can call the core's pure functions there (the DSP library, libgcc). Harmless: user mode can't execute a
     * protected instruction or reach an MMR wherever the code is (PRM rev 2.2 pp. 3-3, 3-4). */
    PAGE_1MB | CPLB_LOCK | CPLB_USER_RD | CPLB_VALID,                    /* 0x20007 */
    /* E251: the async memory banks (nothing of JimOS's is there) are not for user mode: an isolated module that
     * jumps there takes a protection exception (EXCAUSE 0x2B, PRM rev 2.2 p4-78), never a fetch on the external bus.
     * Supervisor code as TE-BOOT's map has it (it never runs there either). */
    PAGE_1MB | CPLB_VALID,                                               /* 0x20001 */
    PAGE_1MB | CPLB_L1_CHBL | CPLB_VALID,                                /* 0x21001 */
    PAGE_1MB | CPLB_L1_CHBL | CPLB_VALID,                                /* 0x21001 */
    PAGE_4MB | CPLB_L1_CHBL | CPLB_USER_RD | CPLB_VALID, PAGE_4MB | CPLB_L1_CHBL | CPLB_USER_RD | CPLB_VALID,
    PAGE_4MB | CPLB_L1_CHBL | CPLB_USER_RD | CPLB_VALID, PAGE_4MB | CPLB_L1_CHBL | CPLB_USER_RD | CPLB_VALID,
    PAGE_4MB | CPLB_L1_CHBL | CPLB_USER_RD | CPLB_VALID, PAGE_4MB | CPLB_L1_CHBL | CPLB_USER_RD | CPLB_VALID,
    PAGE_4MB | CPLB_L1_CHBL | CPLB_USER_RD | CPLB_VALID, PAGE_4MB | CPLB_L1_CHBL | CPLB_USER_RD | CPLB_VALID,
    PAGE_4MB | CPLB_L1_CHBL | CPLB_USER_RD | CPLB_VALID, PAGE_4MB | CPLB_L1_CHBL | CPLB_USER_RD | CPLB_VALID,
    PAGE_4MB | CPLB_L1_CHBL | CPLB_USER_RD | CPLB_VALID, PAGE_4MB | CPLB_L1_CHBL | CPLB_USER_RD | CPLB_VALID,
};

void jim_op1_cache_on(void)
{
    uint32_t mask;
    __asm__ volatile("CLI %0;" : "=d"(mask));
    IMEM_CONTROL = IMEM_RESET; /* off while the map changes */
    __asm__ volatile("SSYNC; CSYNC;");
    for (uint32_t n = 0; n < ICPLBS; n++) {
        ICPLB_DATA(n) = 0; /* as TE-BOOT: every entry invalid first */
    }
    for (uint32_t n = 0; n < ICPLBS; n++) {
        ICPLB_ADDR(n) = map_addr[n];
        ICPLB_DATA(n) = map_data[n];
    }
    __asm__ volatile("SSYNC; CSYNC;");
    IMEM_CONTROL = IMEM_RESET | ENICPLB | IMC; /* 0x7, the stock application's value (E11); IMC 0 -> 1 invalidates */
    __asm__ volatile("SSYNC; CSYNC; STI %0;" : : "d"(mask));
}

/* E171: the write-back page's lines written to SDRAM, `inv`: and invalidated (FLUSH, FLUSHINV: PRM rev 2.2 pp. 17-5, 17-7), over its
 * used part only (about 0.5 MB: 16 K lines, tens of microseconds). */
static void wb_lines(uintptr_t a, uintptr_t end, int inv)
{
    a &= ~(uintptr_t)(LINE - 1u);
    __asm__ volatile("SSYNC;");
    if (inv) {
        for (; a < end; a += LINE) {
            __asm__ volatile("FLUSHINV [%0];" : : "a"(a) : "memory");
        }
    } else {
        for (; a < end; a += LINE) {
            __asm__ volatile("FLUSH [%0];" : : "a"(a) : "memory");
        }
    }
    __asm__ volatile("SSYNC;");
}

void jim_op1_dcache_before_dma(const void *p, uint32_t bytes)
{
    const uintptr_t lo = (uintptr_t)p, hi = lo + bytes, end = (uintptr_t)__sdram_used_end;
    if ((DMEM_CONTROL & DMC_MASK) == 0 || !bytes || hi <= WB_PAGE || lo >= end) {
        return; /* write-through memory: always current, nothing to write back */
    }
    wb_lines(lo < WB_PAGE ? WB_PAGE : lo, hi > end ? end : hi, 1);
}

void jim_op1_dcache_flush_invalidate(const void *p, uint32_t bytes)
{
    if ((DMEM_CONTROL & DMC_MASK) == 0 || !bytes) {
        return;
    }
    wb_lines((uintptr_t)p, (uintptr_t)p + bytes, 1);
}

void jim_op1_cache_off(void)
{
    if (DMEM_CONTROL & DMC_MASK) {
        wb_lines(WB_PAGE, (uintptr_t)__sdram_used_end, 0); /* E171: nothing the core wrote is lost with the cache */
    }
    IMEM_CONTROL = IMEM_RESET;
    __asm__ volatile("SSYNC; CSYNC;");
    DMEM_CONTROL = DMEM_RESET; /* DMC 00 invalidates every line (the write-back page's written back just now) */
    __asm__ volatile("SSYNC; CSYNC;");
}

/* E156: the data CPLBs. Entry 0, L1 data (banks A and B; the scratchpad and the MMRs have default descriptors, PRM
 * p6-53), never replaced; entries 1-15, SDRAM's 4 MB pages but 0x02800000 (the RAM run's staging: crash_entry.S
 * loads it when touched, replacing one). Shared with crash_entry.S's miss handler. */
/* E220 (ADR 0019): no page the core owns is writable in user mode (CPLB_USER_WR clear): only an isolated module's own
 * windows (isolate.c) are. Supervisor code is unaffected (PRM rev 2.2 p6-63). */
#define DATA_SDRAM (PAGE_4MB | CPLB_L1_CHBL | CPLB_WT | CPLB_DIRTY | CPLB_SUPV_WR | CPLB_USER_RD | CPLB_VALID)
#define DATA_UNCACHED (PAGE_4MB | CPLB_DIRTY | CPLB_SUPV_WR | CPLB_USER_RD | CPLB_VALID)
/* E171 (the owner: the screen nearly as important as audio): the core's page, write-back (PRM rev 2.2 p6-40: a line is
 * written to SDRAM only when it is replaced; p6-62: CPLB_WT 0, CPLB_DIRTY set so a store is never a protection
 * exception). .sdram_bss, .sdram and .sdram_rodata: the core's and the UI kit's state, the drawing library's, the
 * display list, the block checksums. Written all the time while drawing; write-through, each store went out to SDRAM.
 * No DMA reads this page; DMA that writes it (the NAND's page reads, memory DMA's clears) is preceded by
 * jim_op1_dcache_before_dma. Locked in entry 1: the miss handler never replaces it (crash_entry.S). */
#define DATA_SDRAM_WB (PAGE_4MB | CPLB_L1_CHBL | CPLB_DIRTY | CPLB_SUPV_WR | CPLB_USER_RD | CPLB_LOCK | CPLB_VALID)

#define PERSIST_PAGE 0x02400000u /* .persist (op1.ld): the frame buffer, the log, the crash record */
const uint32_t jim_op1_dcplb_cached = DATA_SDRAM, jim_op1_dcplb_uncached = DATA_UNCACHED;
uint32_t jim_op1_dcplb_victim = 2u;  /* crash_entry.S: the next entry it replaces, 2-15 (E171: 1 is the write-back page) */
uint32_t jim_op1_dcplb_misses;      /* crash_entry.S counts them */
/* E376: of them, the core's own accesses into the module arena (entry 10, a 1 KB page each) and a module's accesses
 * to a page of its memory beyond its four windows; the rest are the rotation's 4 MB pages. */
uint32_t jim_op1_dcplb_misses_core, jim_op1_dcplb_misses_module;
uint32_t jim_op1_dcplb_recent[16];   /* E236: and keeps the last 16 pages it mapped */
/* E220 (isolate.c): the entries the miss handler rotates through end before this one (16: all; 10 once isolation has
 * 10-15: the arena's supervisor entry and an isolated module's windows), and the module arena's 4 MB page, which the
 * rotation never maps (0xFFFFFFFF: none; a page address never equals it). */
uint32_t jim_op1_dcplb_end = 16u;
uint32_t jim_op1_dcplb_arena = 0xFFFFFFFFu;
uint32_t jim_op1_dcplb_arena2 = 0xFFFFFFFFu; /* E235: the arena's second 4 MB page */

void jim_op1_dcache_on(void)
{
    uint32_t mask;
    __asm__ volatile("CLI %0;" : "=d"(mask));
    DMEM_CONTROL = DMEM_RESET; /* off (and DMC 00: every line invalid) while the map changes */
    __asm__ volatile("SSYNC; CSYNC;");
    for (uint32_t n = 0; n < 16u; n++) {
        DCPLB_DATA(n) = 0;
    }
    DCPLB_ADDR(0) = 0xFF800000u;
    /* E220: CPLB_L1SRAM, an access to unimplemented L1 (or the scratchpad's surroundings) is an exception, not a
     * hardware error forwarded to the EBIU (PRM rev 2.2 p6-63); no user writes: the core's L1 data and the stack. */
    DCPLB_DATA(0) = PAGE_4MB | CPLB_L1SRAM | CPLB_DIRTY | CPLB_SUPV_WR | CPLB_USER_RD | CPLB_LOCK | CPLB_VALID;
    DCPLB_ADDR(1) = WB_PAGE;
    DCPLB_DATA(1) = DATA_SDRAM_WB;
    uint32_t n = 2;
    for (uint32_t page = 0; page < 0x04000000u; page += 0x00400000u) {
        if (page == 0x02800000u || page == WB_PAGE) {
            continue;
        }
        DCPLB_ADDR(n) = page;
        DCPLB_DATA(n) = page == PERSIST_PAGE ? DATA_UNCACHED : DATA_SDRAM;
        n++;
    }
    __asm__ volatile("SSYNC; CSYNC;");
    DMEM_CONTROL = DMEM_CACHE;
    __asm__ volatile("SSYNC; CSYNC; STI %0;" : : "d"(mask));
}

uint32_t jim_op1_cache_dmem(void)
{
    return DMEM_CONTROL;
}

uint32_t jim_op1_dcache_misses(void)
{
    return jim_op1_dcplb_misses;
}

void jim_op1_dcache_miss_kinds(uint32_t *core, uint32_t *module)
{
    *core = jim_op1_dcplb_misses_core;
    *module = jim_op1_dcplb_misses_module;
}

void jim_op1_dcache_invalidate(const void *p, uint32_t bytes)
{
    if ((DMEM_CONTROL & DMC_MASK) == 0 || !bytes) {
        return;
    }
    if (bytes >= CACHE_BYTES) { /* PRM p6-43: DMC cleared and set again invalidates every line */
        uint32_t mask;
        __asm__ volatile("CLI %0; SSYNC;" : "=d"(mask));
        wb_lines(WB_PAGE, (uintptr_t)__sdram_used_end, 0); /* E171: the write-back page's lines kept, then all dropped */
        const uint32_t was = DMEM_CONTROL;
        DMEM_CONTROL = was & ~DMC_MASK;
        __asm__ volatile("CSYNC;");
        DMEM_CONTROL = was;
        __asm__ volatile("CSYNC; STI %0;" : : "d"(mask));
        return;
    }
    uintptr_t a = (uintptr_t)p & ~(uintptr_t)(LINE - 1u);
    const uintptr_t end = (uintptr_t)p + bytes;
    __asm__ volatile("SSYNC;");
    for (; a < end; a += LINE) {
        __asm__ volatile("FLUSHINV [%0];" : : "a"(a) : "memory");
    }
    __asm__ volatile("SSYNC;");
}

void jim_op1_icache_written(const void *p, uint32_t bytes)
{
    uintptr_t a = (uintptr_t)p & ~(uintptr_t)(LINE - 1u);
    const uintptr_t end = (uintptr_t)p + bytes;
    __asm__ volatile("SSYNC;" : : : "memory");
    for (; a < end; a += LINE) {
        __asm__ volatile("IFLUSH [%0];" : : "a"(a) : "memory");
    }
    __asm__ volatile("SSYNC; CSYNC;" : : : "memory");
}

uint32_t jim_op1_cache_imem(void)
{
    return IMEM_CONTROL;
}

/* Written by tools/mkldr.py into the image it builds (E95); zero in the ELF. In L1 data (.rodata). */
const volatile uint32_t jim_op1_text_sdram_sum __attribute__((used)) = 0;

int jim_op1_text_sdram_check(uint32_t *sum, uint32_t *bytes)
{
    const volatile uint32_t *p = (const volatile uint32_t *)__text_sdram_start;
    const volatile uint32_t *end = (const volatile uint32_t *)__text_sdram_end;
    uint32_t s = 0;
    for (; p < end; p++) {
        s = ((s << 1) | (s >> 31)) + *p;
    }
    *sum = s;
    *bytes = (uint32_t)(__text_sdram_end - __text_sdram_start);
    const uint32_t want = jim_op1_text_sdram_sum;
    return want == 0 ? -1 : want == s;
}
