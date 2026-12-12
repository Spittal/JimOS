/*
 * Run an image from RAM, sent over USB (op1_ramrun.h; M3.3, E45; SAFETY.md S5's developer commands).
 *
 * Receiving runs as ordinary code. The loader (ramrun_load) lives in SDRAM (.ramrun_text) and calls nothing
 * outside itself: it replaces L1, code and data, under its own feet otherwise. It writes only SDRAM and L1 (L1
 * instruction memory by memory DMA, as the boot ROM does), never NAND, OTP or an I2C register.
 */
#include "jim/platform/op1_ramrun.h"

#include "jim/platform/op1_cache.h"
#include "jim/platform/op1_cycles.h"
#include "jim/platform/op1_usb.h"

void jim_crash_clean(void) __attribute__((weak)); /* E69 (crash.c), in images that have it */
void jim_hal_op1_display_home(void) __attribute__((weak)); /* E169 (hal_op1.c): the video back on the first frame */
#define MMR16(address) (*(volatile uint16_t *)(address))
#define MMR32(address) (*(volatile uint32_t *)(address))

#define STAGING ((volatile uint8_t *)0x02800000u) /* 1 MB, outside every image's sections (op1.ld) */

/* The record lives where every image finds it, untouched by loading or start-up (op1.ld, .persist). */
static jim_op1_ramrun_handoff record __attribute__((section(".persist.0record"), aligned(32)));

static uint32_t received;   /* the highest byte received + 1 */
static uint32_t run_length; /* nonzero: the run was asked for, with this length */
static uint32_t loads;      /* images run from RAM since the installed image started (from the record) */
static char running_script;

static uint32_t crc32(volatile const uint8_t *p, uint32_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++) {
            c = c & 1u ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        }
    }
    return ~c;
}

static uint32_t le32(volatile const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

const volatile uint8_t *jim_op1_ramrun_staged(uint32_t *got)
{
    *got = received;
    return STAGING;
}

uint32_t jim_op1_ramrun_staged_crc(uint32_t n)
{
    return crc32(STAGING, n);
}

int jim_op1_ramrun_vendor_out(uint8_t request, uint16_t value, uint16_t index, const uint8_t *data,
                              unsigned length)
{
    if (request == JIM_OP1_RAMRUN_CHUNK_REQUEST) {
        const uint32_t offset = (uint32_t)value | (uint32_t)index << 16;
        if (length == 0 || offset > JIM_OP1_RAMRUN_MAX - length) {
            return -1;
        }
        for (unsigned i = 0; i < length; i++) {
            STAGING[offset + i] = data[i];
        }
        if (offset + length > received) {
            received = offset + length;
        }
        run_length = 0;
        return 0;
    }
    if (request == JIM_OP1_RAMRUN_RUN_REQUEST && value == JIM_OP1_RAMRUN_RUN_VALUE && length == 8) {
        const uint32_t n = le32(data), crc = le32(data + 4);
        /* An LDR: at least a header, the first one signed 0xAD and flagged FIRST (0x4000). */
        if (n < 32 || n > received || STAGING[3] != 0xAD || !(le32(STAGING) & 0x4000u) || crc32(STAGING, n) != crc) {
            return -1;
        }
        run_length = n;
        return 0;
    }
    return -1;
}

int jim_op1_ramrun_handoff_take(jim_op1_ramrun_handoff *out)
{
    uint32_t lo, hi;
    __asm__ volatile("%0 = CYCLES; %1 = CYCLES2;" : "=d"(lo), "=d"(hi));
    const uint64_t now = (uint64_t)hi << 32 | lo;
    const uint64_t stamp = (uint64_t)record.stamp_hi << 32 | record.stamp_lo;
    const int valid = record.magic == JIM_OP1_RAMRUN_MAGIC && now >= stamp &&
                      now - stamp < 2ull * 400u * JIM_OP1_CYCLES_PER_MS * 1000u;
    if (valid) {
        out->magic = record.magic;
        out->stamp_lo = record.stamp_lo;
        out->stamp_hi = record.stamp_hi;
        out->script = record.script;
        out->watchdog = record.watchdog;
        out->loads = record.loads;
        loads = record.loads;
    }
    record.magic = 0; /* consumed, or stale */
    return valid;
}

void jim_op1_ramrun_feed(void)
{
    MMR32(0xFFC00208u) = 0; /* WDOG_STAT, a 32-bit register: any 32-bit write reloads the count (a 16-bit store
                             * is ignored: E45's first RAM run on the unit was restarted after 8 s) */
}

/* ---- the loader: SDRAM only, calls nothing ---- */

#define WDOG_CTL 0xFFC00200u
#define WDOG_CNT 0xFFC00204u
#define USB_POWER 0xFFC03804u
#define MDMA_D0 0xFFC00F00u
#define MDMA_S0 0xFFC00F40u
#define DMA3_CONFIG 0xFFC00CC8u
#define DMA4_CONFIG 0xFFC00D08u
#define SPORT0_TCR1 0xFFC00800u
#define SPORT0_RCR1 0xFFC00820u

static void ramrun_load(uint32_t length, char script, uint32_t count) __attribute__((noreturn, noinline,
                                                                                   section(".ramrun_text")));
static void ramrun_load(uint32_t length, char script, uint32_t count)
{
    __asm__ volatile("CLI R0;" ::: "R0");
    /* The watchdog first: 8 s at the 80 MHz system clock. If anything below or the new image hangs, the
     * processor restarts into the installed image. */
    MMR16(WDOG_CTL) = 0x0AD0u;
    __asm__ volatile("SSYNC;");
    MMR16(WDOG_CTL) = 0x8AD0u; /* WDRO cleared, now it is disabled (HRM 12-8; else the count starts at 0xFFFFFFFF) */
    MMR32(WDOG_CNT) = 8u * 80000000u;
    MMR16(WDOG_CTL) = 0x0000u;
    __asm__ volatile("SSYNC;");
    /* Quiet what the old image started, but the panel's video (DMA0, timers, PPI): it keeps streaming. */
    MMR16(USB_POWER) = 0; /* disconnect: the new image connects afresh */
    MMR16(SPORT0_TCR1) = 0;
    MMR16(SPORT0_RCR1) = 0;
    MMR16(DMA3_CONFIG) = 0;
    MMR16(DMA4_CONFIG) = 0;
    MMR16(MDMA_S0 + 0x08) = 0;
    MMR16(MDMA_D0 + 0x08) = 0;
    __asm__ volatile("SSYNC;");

    static uint32_t zero __attribute__((section(".persist")));
    zero = 0; /* .persist is never initialised */
    uint32_t pos = 0, entry = 0;
    while (pos + 16 <= length) {
        volatile const uint8_t *h = STAGING + pos;
        const uint32_t code = (uint32_t)h[0] | (uint32_t)h[1] << 8 | (uint32_t)h[2] << 16 | (uint32_t)h[3] << 24;
        const uint32_t addr = (uint32_t)h[4] | (uint32_t)h[5] << 8 | (uint32_t)h[6] << 16 | (uint32_t)h[7] << 24;
        const uint32_t n = (uint32_t)h[8] | (uint32_t)h[9] << 8 | (uint32_t)h[10] << 16 | (uint32_t)h[11] << 24;
        if ((code >> 24) != 0xADu) {
            for (;;) { /* not an LDR block: wait for the watchdog */
            }
        }
        const uint32_t flags = code & 0xFFF0u;
        pos += 16;
        if (flags & 0x8000u) { /* FINAL: the entry */
            entry = addr;
            break;
        }
        if (flags & 0x1000u) { /* IGNORE (with FIRST): nothing to load */
            continue;
        }
        const int fill = (flags & 0x0100u) != 0;
        /* L1 instruction memory must be written by memory DMA. Everything else is too when the count is even (E63):
         * the core's byte copies into SDRAM, beside the panel's video DMA reading its frame there, could starve the
         * PPI and shift the picture for good; memory DMA ranks below the PPI's channel. */
        if ((addr >= 0xFFA00000u && addr < 0xFFB00000u) || (n % 2u == 0u && addr % 2u == 0u && n / 2u <= 0xFFFFu)) {
            /* By memory DMA, 16 bits at a time. */
            MMR16(MDMA_D0 + 0x28) = 0x0003u;
            MMR32(MDMA_S0 + 0x04) = fill ? (uint32_t)&zero : (uint32_t)(STAGING + pos);
            MMR16(MDMA_S0 + 0x10) = (uint16_t)(n / 2u);
            MMR16(MDMA_S0 + 0x14) = fill ? 0 : 2;
            MMR32(MDMA_D0 + 0x04) = addr;
            MMR16(MDMA_D0 + 0x10) = (uint16_t)(n / 2u);
            MMR16(MDMA_D0 + 0x14) = 2;
            MMR16(MDMA_S0 + 0x08) = 0x0005u;           /* 16-bit, enabled */
            MMR16(MDMA_D0 + 0x08) = 0x0087u;           /* write, 16-bit, interrupt on done, enabled */
            __asm__ volatile("SSYNC;");
            while (!(MMR16(MDMA_D0 + 0x28) & 0x0003u)) {
            }
            MMR16(MDMA_S0 + 0x08) = 0;
            MMR16(MDMA_D0 + 0x08) = 0;
        } else {
            volatile uint8_t *d = (volatile uint8_t *)addr;
            for (uint32_t i = 0; i < n; i++) {
                d[i] = fill ? 0 : STAGING[pos + i];
            }
        }
        if (!fill) {
            pos += n;
        }
    }
    if (!entry) {
        for (;;) { /* no FINAL block: wait for the watchdog */
        }
    }
    uint32_t lo, hi;
    __asm__ volatile("%0 = CYCLES; %1 = CYCLES2;" : "=d"(lo), "=d"(hi));
    record.stamp_lo = lo;
    record.stamp_hi = hi;
    record.script = script;
    record.watchdog = 1;
    record.loads = count;
    record.magic = JIM_OP1_RAMRUN_MAGIC;
    __asm__ volatile("SSYNC; P0 = %0; JUMP (P0);" : : "d"(entry) : "P0");
    for (;;) {
    }
}

void jim_op1_ramrun_set_script(char script)
{
    running_script = script;
}

int jim_op1_ramrun_pending(void)
{
    return run_length != 0;
}

void jim_op1_ramrun_service(void)
{
    if (!run_length) {
        return;
    }
    const uint32_t start = jim_op1_cycles();
    while (jim_op1_cycles() - start < 50u * JIM_OP1_CYCLES_PER_MS) {
        jim_op1_usb_poll(); /* the status stage */
    }
    /* E63: the loader is copied from where it was loaded to where it runs (op1.ld), an address no image loads
     * into: loading cannot overwrite the loader that is running, however it changes. */
    extern const uint8_t __ramrun_text_load[], __ramrun_text_start[], __ramrun_text_end[];
    volatile const uint8_t *from = __ramrun_text_load;
    volatile uint8_t *to = (volatile uint8_t *)__ramrun_text_start;
    const uint32_t size = (uint32_t)(__ramrun_text_end - __ramrun_text_start);
    for (uint32_t i = 0; i < size; i++) {
        to[i] = from[i];
    }
    __asm__ volatile("SSYNC;");
    for (uint32_t at = (uint32_t)__ramrun_text_start & ~31u; at < (uint32_t)__ramrun_text_end; at += 32u) {
        __asm__ volatile("IFLUSH [%0]; SSYNC;" : : "a"(at)); /* no stale instructions, if a cache holds any */
    }
    if (jim_crash_clean) {
        jim_crash_clean(); /* E69: a hand-over, not a hang */
    }
    if (jim_hal_op1_display_home) {
        jim_hal_op1_display_home(); /* E169: the next image draws into the first frame */
    }
    /* E95: the cache off before the loader runs: it loads the next image's L1 code, perhaps to 0xFFA10000 as SRAM, and
     * its code in SDRAM where this image's cached lines would otherwise still be served. */
    __asm__ volatile("CLI R0;" ::: "R0");
    jim_op1_cache_off();
    /* Through a pointer: the loader is in SDRAM, out of a direct CALL's reach from L1. */
    void (*volatile load)(uint32_t, char, uint32_t) = ramrun_load;
    load(run_length, running_script, loads + 1);
    for (;;) {
    }
}
