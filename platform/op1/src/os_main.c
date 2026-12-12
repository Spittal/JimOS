/*
 * jimos-os: the JimOS core (core/os) on the OP-1, behind jim/hal.h. The same
 * shell the simulator runs (tests/ui/shell.jss), driven by the unit's keys
 * and encoders (keys.c, E39). Serves USB: the restart request (E34) and the log (vendor
 * request 3, `jimos log`, E37).
 * Built and gated like any image; to hardware only as a released package
 * (SAFETY.md S5).
 */
#include <stdint.h>

#include "accel.h"
#include "bulk.h"
#include "nand_read.h"
#include "nand_write.h"
#include "store_nand.h"
#include "store_usb.h"
#include "disk_mode.h"
#include "leds.h"
#include "rtc.h"
#include "crash.h"
#include "hal_op1.h"
#include "keys.h"
#include "volume.h"
#include "gauge.h"
#include "radio.h"
#include "jim/date.h"
#include "jim/os.h"
#include "jim/modfile.h"
#include "jim/platform/op1_audio.h"
#include "jim/platform/op1_cache.h"
#include "jim/platform/op1_clocks.h"
#include "jim/platform/op1_cycles.h"
#include "jim/platform/op1_codec.h"
#include "jim/platform/op1_display.h"
#include "jim/platform/op1_restart.h"
#include "jim/platform/op1_panel.h"
#include "jim/platform/op1_ramrun.h"
#include "jim/platform/op1_twi.h"
#include "jim/platform/op1_usb.h"
void jim_op1_isolation_start(void); /* isolate_ops.c (ADR 0019) */
#ifdef JIM_TEST_TAPESTORE
void jim_op1_tapestore_test(uint32_t now_ms, uint8_t *memory); /* tapestore_test.c (E301) */
#define TAPESTORE_TEST_BYTES (1u << 20) /* the multitrack's share's first MB, kept from the core for the test: an
                                         * isolated tape is lent from 0x00400000 (E286), so its 24 MB are as ever */
#endif
#ifdef JIM_TEST_ISOLATE
void jim_op1_isolate_test_init(void);      /* isolate_test.c (E220) */
void jim_op1_isolate_test_main(uint32_t now_ms);
#endif

/* In .persist (op1.ld, E45): the same address in every image, so the panel keeps streaming it across a RAM run. */
static jim_rgb565 frame[JIM_OP1_DISPLAY_MAX_PIXELS] __attribute__((section(".persist.1frame"), aligned(32)));
/* E169: the second frame: one is shown whole while the other is drawn, swapped at the panel's refresh */
static jim_rgb565 frame2[JIM_OP1_DISPLAY_MAX_PIXELS] __attribute__((section(".persist.6frame"), aligned(32)));

#define SCREEN_REQUEST 7u

#ifdef JIM_TEST_NAND
#include "nand_read.h"
/* jimos-os-nandread (M7 storage stage 2, E119): the storage area read raw over USB, read
 * only (SAFETY.md S3's read-only NAND code). Vendor request 13, `at` = (block * 64 + page) << 12 | column: up to 64
 * bytes of that page from that column (0-2111, the spare at 2048). Only blocks 132-4095 (the storage area), never
 * TE-BOOT's or the application's. Main loop (the USB handlers run there), between the store's steps. */
#define NAND_DUMP_REQUEST 13u
static int nand_dump_reply(uint32_t at, uint8_t *out, unsigned max)
{
    const uint32_t page = at >> 12, column = at & 0xFFFu;
    const uint32_t block = page / JIM_NAND_PAGES;
    if (block < 132u || block >= JIM_NAND_BLOCKS || column >= JIM_NAND_PAGE + JIM_NAND_SPARE) {
        return -1;
    }
    const uint32_t left = JIM_NAND_PAGE + JIM_NAND_SPARE - column;
    const uint32_t n = left < max ? left : max;
    return jim_nand_read(block, page % JIM_NAND_PAGES, column, out, n) ? -1 : (int)n;
}
#endif

/* ---- ADR 0018: a module file loaded into RAM (SAFETY.md S5's developer commands: "a module to load into RAM").
 * The file is sent with request 4's chunks into the RAM run's staging area (ramrun.c); then request 15, host to
 * device, value 0x7E57, 8 bytes of data: its length and CRC-32 (little endian), refused (stalled) unless they match
 * what was received. The main loop loads it at its next pass (jim_os_module_load: checked, linked against the core's
 * exports, copied into the module code memory; the audio path takes it at the next block). Request 15, device to
 * host: a byte 1 while one waits to load (else 0), a byte counting the loads asked, then what the last load or unload
 * did, as text from the character the request's value and index name (E266: a reply holds 62 of them; the tool asks
 * on from there until a reply comes short). Nothing is written but SDRAM; nothing persists. Any other value is refused
 * (E276: 0x7E58 loaded the copy privileged, E237, and 0x7E59 granted it capabilities, E273; both are unknown values
 * again, since what a file's manifest declares is what it is given). ---- */
#define MODULE_REQUEST 15u
#define MODULE_VALUE 0x7E57u
static volatile uint32_t module_length; /* nonzero: a file staged, waiting for the main loop */
static uint8_t module_asked;

static int module_reply(uint32_t at, uint8_t *out, unsigned max)
{
    if (max < 3u) {
        return -1;
    }
    out[0] = module_length != 0u;
    out[1] = module_asked;
    const char *text = jim_os_module_last();
    uint32_t length = 0;
    while (text[length]) {
        length++;
    }
    unsigned n = 2;
    for (uint32_t i = at; i < length && n < max; i++) { /* E266: the text from `at`, so a long reason comes whole */
        out[n++] = (uint8_t)text[i];
    }
    return (int)n;
}

/* Its frame (the reason's text) off the main loop's deepest path, which draws (check_stack; E273). */
__attribute__((noinline)) static void module_service(void)
{
    const uint32_t n = module_length;
    if (!n) {
        return;
    }
    uint32_t got;
    const volatile uint8_t *file = jim_op1_ramrun_staged(&got);
    char why[80];
    (void)jim_os_module_load((const void *)file, n, "usb", why, sizeof why);
    module_length = 0;
}

static int module_out(uint16_t value, const uint8_t *data, unsigned length)
{
    if (value != MODULE_VALUE || length != 8u || module_length) {
        return -1;
    }
    const uint32_t n = (uint32_t)data[0] | (uint32_t)data[1] << 8 | (uint32_t)data[2] << 16 | (uint32_t)data[3] << 24;
    const uint32_t crc = (uint32_t)data[4] | (uint32_t)data[5] << 8 | (uint32_t)data[6] << 16 |
                         (uint32_t)data[7] << 24;
    uint32_t got;
    (void)jim_op1_ramrun_staged(&got);
    if (n < 16u || n > got || n > JIM_MODFILE_MAX || jim_op1_ramrun_staged_crc(n) != crc) {
        return -1;
    }
    module_asked++;
    module_length = n;
    return 0;
}

/* ---- E278: the clock (SAFETY.md S5's developer commands, S11): `jimos clock`. Request 16, device to host: 8 bytes,
 * the year (little endian), month, day, hour, minute, second as the real-time clock reads now, then flags: bit 0 the
 * clock looks set, bit 1 a set is landing (the time read is still the old one), bit 2 the last set failed. Request 16,
 * host to device, value 0x7E57, 7 bytes: the year (little endian), month, day, hour, minute, second to set the clock
 * to; refused (stalled) unless they are a time a clock may be set to (jim/date.h: a real date, 2011-01-01 to
 * 2099-09-18) and no earlier one still waits. The main loop asks the core (jim_os_clock_set, which checks it again),
 * and the clock takes it within two seconds (rtc.c). Nothing else sets the clock. ---- */
#define CLOCK_REQUEST 16u
#define CLOCK_VALUE 0x7E57u
static volatile uint32_t clock_asked; /* jim/date.h's packed time waiting for the main loop; 0: none */

static int clock_reply(uint8_t *out, unsigned max)
{
    jim_hal_datetime now;
    if (max < 8u || jim_rtc_read(&now)) {
        return -1;
    }
    const int how = jim_rtc_set(0);
    out[0] = (uint8_t)now.year;
    out[1] = (uint8_t)(now.year >> 8);
    out[2] = now.month;
    out[3] = now.day;
    out[4] = now.hour;
    out[5] = now.minute;
    out[6] = now.second;
    out[7] = (uint8_t)((now.set ? 1u : 0u) | (how == JIM_CLOCK_SET_PENDING || clock_asked ? 2u : 0u) |
                       (how == JIM_CLOCK_SET_FAILED ? 4u : 0u));
    return 8;
}

static int clock_out(uint16_t value, const uint8_t *data, unsigned length)
{
    if (value != CLOCK_VALUE || length != 7u || clock_asked) {
        return -1;
    }
    const uint32_t word = jim_date_pack((uint32_t)data[0] | (uint32_t)data[1] << 8, data[2], data[3], data[4], data[5],
                                        data[6]);
    if (!word) {
        return -1;
    }
    clock_asked = word;
    return 0;
}

/* The main loop's part: the time handed to the core, as a module's time-set request is. */
__attribute__((noinline)) static void clock_service(void)
{
    const uint32_t word = clock_asked;
    if (!word) {
        return;
    }
    uint16_t year;
    uint8_t month, day;
    jim_date_from_days(word >> 17, &year, &month, &day);
    if (jim_os_clock_set(year, month, day, (word >> 12) & 31u, (word >> 6) & 63u, word & 63u)) {
        jim_hal_log(JIM_LOG_WARN, "usb", "clock set: the core refused it");
    }
    clock_asked = 0;
}

static int vendor_in(uint8_t request, uint16_t value, uint16_t index, uint8_t *out, unsigned max)
{
    if (request == CLOCK_REQUEST) {
        return clock_reply(out, max); /* jimos clock (E278) */
    }
    if (request == JIM_CRASH_REQUEST) {
        return jim_crash_reply(value, out, max); /* jimos crash (E69) */
    }
    if (request == SCREEN_REQUEST) {
        return jim_hal_op1_screen_reply(value, index, out, max); /* jimos screenshot --target device (E64) */
    }
#ifdef JIM_TEST_NAND
    if (request == NAND_DUMP_REQUEST) {
        return nand_dump_reply((uint32_t)value | (uint32_t)index << 16, out, max); /* tools/nand_dump.py (M7) */
    }
#endif
    if (request == MODULE_REQUEST) {
        return module_reply((uint32_t)value | (uint32_t)index << 16, out, max); /* jimos module push: the last load */
    }
    if (request == JIM_STORE_USB_IN) {
        return jim_op1_store_usb_in((uint32_t)value | (uint32_t)index << 16, out, max); /* jimos ls, pull, backup */
    }
    return request == JIM_OP1_USB_LOG_REQUEST ? jim_hal_op1_log_reply(value, index, out, max) : -1;
}

/* ---- E61: input events over USB (SAFETY.md S5's developer commands): vendor request 6, the action in value (0 key
 * down, 1 key up, 2 encoder turn), the turn's detents in index (signed), the key's or encoder's name as data
 * (op1emu's names: "c4", "synth", "enc1"). Queued here; the main loop feeds them to the OS as real ones. ---- */
#define INPUT_REQUEST 6u
static jim_input injected[32];
static volatile uint32_t injected_head, injected_tail;

static int vendor_out(uint8_t request, uint16_t value, uint16_t index, const uint8_t *data, unsigned length)
{
    const int store = jim_op1_store_usb_out(request, (uint32_t)value | (uint32_t)index << 16, data, length);
    if (store != -2) {
        return store; /* jimos push, restore, rm (ADR 0011) */
    }
    if (request == MODULE_REQUEST) {
        return module_out(value, data, length); /* jimos module push (ADR 0018) */
    }
    if (request == CLOCK_REQUEST) {
        return clock_out(value, data, length); /* jimos clock set (E278; SAFETY.md S5, S11) */
    }
    if (request != INPUT_REQUEST) {
        if (jim_os_standby()) {
            /* E361: no run from RAM in standby. A run's start takes the panel as up and streaming (the warm start),
             * but standby has stopped its video and cut its supply: the new image must never drive an unpowered
             * panel (SAFETY.md S8). Switch on first (which restarts), then run. */
            return -1;
        }
        return jim_op1_ramrun_vendor_out(request, value, index, data, length); /* jimos run (E45) */
    }
    char name[16];
    if (length == 0 || length >= sizeof name || value > 2u || injected_head - injected_tail >= 32u) {
        return -1;
    }
    for (unsigned i = 0; i < length; i++) {
        name[i] = (char)data[i];
    }
    name[length] = 0;
    jim_input event = { JIM_INPUT_KEY_DOWN, 0, 0 };
    if (value == 2u) {
        const jim_encoder encoder = jim_encoder_from_name(name);
        if (encoder >= JIM_ENCODER_COUNT) {
            return -1;
        }
        event.kind = JIM_INPUT_TURN;
        event.id = (uint8_t)encoder;
        event.delta = (int8_t)(uint8_t)index;
    } else {
        const jim_key key = jim_key_from_name(name);
        if (key == JIM_KEY_NONE) {
            return -1;
        }
        event.kind = value == 0u ? JIM_INPUT_KEY_DOWN : JIM_INPUT_KEY_UP;
        event.id = (uint8_t)key;
    }
    injected[injected_head & 31u] = event;
    injected_head = injected_head + 1u;
    return 0;
}

static void log_number(const char *what, uint32_t value, int hex);
static void log_number(const char *what, uint32_t value, int hex)
{
    char line[48], n[12];
    jim_str_copy(line, sizeof line, what);
    if (hex) {
        jim_hex(n, value, 4);
    } else {
        jim_decimal(n, (int32_t)value);
    }
    jim_str_append(line, sizeof line, n);
    jim_hal_log(JIM_LOG_INFO, "codec", line);
}

/* E43, E44: SPORT0's pins as the stock firmware sets them, expander 0x27's GP5 high, then the codec as master with
 * its outputs off, and the frame rate it sends. With R8 0x22 the frame rate is the master clock / 384: 44,100 Hz
 * means 16.9344 MHz, the stock application's clock. */
static int codec_clocked; /* E57: the measurement saw the codec's clock (status 0) */

static void measure_codec(char script)
{
    if (jim_op1_panel_audio_pins(script) != 0) {
        jim_hal_log(JIM_LOG_INFO, "codec", "not measured: no stock pin reading for this panel's board");
        return;
    }
    /* E53: PG1 high first, as the stock firmware's power code does (E52; SAFETY.md S8). */
    log_number("PG1 high: ", (uint32_t)jim_op1_panel_audio_power(script), 0);
    /* E54: the power manager's regulator enables, register 1 = 0xFE, as the stock firmware writes at every start
     * (SAFETY.md S4, S8; the owner's approval), then 100 ms for the regulators to come up. */
    log_number("power manager register 1 = 0xFE: status ", (uint32_t)jim_op1_twi_write(0x09, 0x01, 0xFE), 0);
    jim_op1_wait_cycles(100u * JIM_OP1_CYCLES_PER_MS);
    static jim_op1_codec_measure m;
    jim_op1_codec_measure_clock(&m, 50); /* E62: 50 ms tells whether the clock runs (about 4,410 words) */
    log_number("status ", (uint32_t)m.status, 0);
    codec_clocked = m.status == 0;
    log_number("words in 50 ms (4410 = clocked): ", m.words, 0);
    log_number("overflows ", m.overflows, 0);
    log_number("SPORT0 STAT ", m.stat, 1);
}

/* Fast memory for module states (docs/memory.md): L1 data bank B's and bank A's room, given to the core with bank A2's
 * (jim_os_memory); the core decides which module uses it (by role), never this file. */
static uint64_t fast_b[5120 / 8] __attribute__((section(".l1b"), aligned(32))); /* 5 KB: bank B less its floor */
/* .bss: bank A (E156: less the audio path's state). E326: 128 bytes more, so the synth's share (1792: the notes'
 * expression) leaves bank A's 128 shared as before. The isolation test image (E220) has its own state in bank A and
 * 12 bytes free: there the share takes the whole region, as no synth is measured. */
#ifdef JIM_TEST_ISOLATE
static uint64_t fast_a[1792 / 8] __attribute__((aligned(32)));
#else
static uint64_t fast_a[1920 / 8] __attribute__((aligned(32)));
#endif

/* E72: the power switch hunt (M3.12). The system interrupt controller's raw status (SIC_ISR0, SIC_ISR1: a
 * peripheral's interrupt line, masked or not; reads only): each bit that starts to move is logged once, with the
 * time. The busy ones (audio DMA, USB, I2C) show up in the first seconds; a later one came from something else. */
#define SIC_ISR0 (*(volatile uint32_t *)0xFFC00120u)
#define SIC_ISR1 (*(volatile uint32_t *)0xFFC00160u)
#define SIC_IMASK0 (*(volatile uint32_t *)0xFFC0010Cu) /* E203: which interrupts JimOS serves (read) */
#define SIC_IMASK1 (*(volatile uint32_t *)0xFFC0014Cu)
#define SIC_IWR0 (*(volatile uint32_t *)0xFFC00124u) /* E203: which may wake the core from IDLE */
#define SIC_IWR1 (*(volatile uint32_t *)0xFFC00164u)

static void watch_interrupts(void)
{
    static uint32_t last[2], seen[2];
    static int started;
    const uint32_t now[2] = { SIC_ISR0, SIC_ISR1 };
    for (int i = 0; i < 2; i++) {
        const uint32_t fresh = started ? (now[i] ^ last[i]) & ~seen[i] : 0u;
        if (fresh) {
            seen[i] |= fresh;
            char line[64], n[12];
            jim_str_copy(line, sizeof line, i ? "SIC_ISR1 new " : "SIC_ISR0 new ");
            jim_hex(n, fresh, 8);
            jim_str_append(line, sizeof line, n);
            jim_str_append(line, sizeof line, ", now ");
            jim_hex(n, now[i], 8);
            jim_str_append(line, sizeof line, n);
            jim_hal_log(JIM_LOG_INFO, "irq", line);
        }
        last[i] = now[i];
    }
    if (!started) {
        started = 1;
        char line[64], n[12];
        jim_str_copy(line, sizeof line, "SIC_ISR0 ");
        jim_hex(n, now[0], 8);
        jim_str_append(line, sizeof line, n);
        jim_str_append(line, sizeof line, " SIC_ISR1 ");
        jim_hex(n, now[1], 8);
        jim_str_append(line, sizeof line, n);
        jim_hal_log(JIM_LOG_INFO, "irq", line);
    }
}

#ifdef JIM_TEST_BURST
static uint32_t burst_passes; /* E103: the burst's main-loop passes since the last report */
#endif

/* ADR 0011: the storage, JimOS's filesystem on the NAND (store_nand.c, yaffs_fs.c) through the guarded driver
 * (SAFETY.md S3). In .slow: the index (1.5 MB: 3,000 objects, 200,000 chunks) and the write queue (3 MB: a 24 s sample,
 * the longest a sampler holds, written whole, with room to spare). */
#define STORE_INDEX_BYTES (1536u << 10)
#define STORE_QUEUE_BYTES (3u << 20)
static uint8_t store_index[STORE_INDEX_BYTES] __attribute__((section(".slow.0store"), aligned(32)));
static uint8_t store_queue[STORE_QUEUE_BYTES] __attribute__((section(".slow.0store"), aligned(32)));

static int store_read(void *ctx, uint32_t block, uint32_t page, uint32_t column, uint8_t *out, uint32_t n)
{
    (void)ctx;
    return jim_nand_read(block, page, column, out, n);
}

/* E136: what the NFC's page mode did: reads by it, reads by the core after it refused or failed. */
static uint32_t store_dma_reads, store_core_reads;

/* E136: whole 256-byte parts by the NFC's page mode (DMA2) with the ECC it computed (nand_write.c); else by the core,
 * the ECC computed here (the page mode off, or a buffer out of the DMA's reach: the log says so once). */
static int store_read_parts(void *ctx, uint32_t block, uint32_t page, uint32_t first, uint32_t count, uint8_t *out,
                            uint16_t *ecc, uint8_t *spare, uint32_t spare_n)
{
    (void)ctx;
    if (jim_nand_read_parts(block, page, first, count, out, ecc, spare, spare_n) == 0) {
        store_dma_reads++;
        return 1;
    }
    if (!store_core_reads++) {
        uint16_t pmap = 0;
        const int s = jim_nand_dma_state(&pmap);
        char line[80], n[12];
        jim_str_copy(line, sizeof line, "nand: a read by the core, page mode state ");
        jim_decimal(n, s);
        jim_str_append(line, sizeof line, n);
        jim_str_append(line, sizeof line, ", dma2 map ");
        jim_hex(n, pmap, 4);
        jim_str_append(line, sizeof line, n);
        jim_hal_log(s == 1 ? JIM_LOG_INFO : JIM_LOG_WARN, "store", line);
    }
    if (jim_nand_read(block, page, 256u * first, out, 256u * count) ||
        (spare_n && jim_nand_read(block, page, JIM_NAND_PAGE, spare, spare_n))) {
        return -1;
    }
    for (uint32_t k = 0; k < count; k++) {
        jim_yaffs_hamming(out + 256u * k, &ecc[2u * k], &ecc[2u * k + 1u]);
    }
    return 0;
}

static int store_erase(void *ctx, uint32_t block)
{
    (void)ctx;
    return jim_nand_erase(block);
}

static int store_program(void *ctx, uint32_t block, uint32_t page, const uint8_t *data, const uint8_t *spare)
{
    (void)ctx;
    return jim_nand_program(block, page, data, spare);
}

static int store_mark_bad(void *ctx, uint32_t block)
{
    (void)ctx;
    return jim_nand_mark_bad(block);
}

static void store_line(const char *a, uint32_t v, const char *b, uint32_t w)
{
    char line[96], n[12];
    jim_str_copy(line, sizeof line, a);
    jim_decimal(n, (int32_t)v);
    jim_str_append(line, sizeof line, n);
    jim_str_append(line, sizeof line, b);
    jim_decimal(n, (int32_t)w);
    jim_str_append(line, sizeof line, n);
    jim_hal_log(JIM_LOG_INFO, "store", line);
}

/* Every main-loop pass: a mount step or at most one NAND operation (yaffs_fs.h); what the mount found, once; a step
 * over 8 ms, logged (the UI's smoothness). */
/* E376: the mount was begun. Without it (the NAND didn't answer, or no memory) the filesystem's state stays 0, which
 * reads as "mounting": the loop below then spun its whole 4 ms in every pass, for good. */
static int store_begun;

static void store_service(uint32_t now_ms)
{
    static int logged = -1;
    const uint32_t t0 = jim_op1_cycles();
    jim_op1_store_tick();
    /* While mounting, more steps in this pass while it stays short: the mount was bound by the loop's ~5 ms a pass,
     * not by its work (E136: 394 steps, 2.0 s). Each step is bounded; stop once 4 ms have gone. */
    while (store_begun && jim_op1_store_fs()->state == JIM_FS_MOUNTING &&
           jim_op1_cycles() - t0 < 4u * JIM_OP1_CYCLES_PER_MS) {
        jim_op1_store_tick();
    }
    jim_op1_store_usb_tick();
    const uint32_t us = (jim_op1_cycles() - t0) / (JIM_OP1_CYCLES_PER_MS / 1000u);
    const jim_fs *fs = jim_op1_store_fs();
    if (fs->state != logged) {
        logged = fs->state;
        if (fs->state == JIM_FS_READY) {
            jim_fs_stats s;
            jim_fs_stats_of(fs, &s);
            store_line("mounted at ms ", now_ms, ", steps ", s.mount_steps);
            store_line("mount: reads ", s.mount_reads, ", bytes ", s.mount_bytes);
            store_line("nand page mode: reads ", store_dma_reads, ", by the core ", store_core_reads);
            store_line("blocks: used ", s.blocks_used, ", free ", s.blocks_free);
            store_line("blocks: bad ", s.blocks_bad, ", checkpoint ", s.blocks_checkpoint);
            store_line("summaries ", s.summaries, ", without ", s.no_summary);
            store_line("objects ", s.objects, ", chunks ", s.chunks);
            store_line("ecc fixed ", s.ecc_fixed, ", failed ", s.ecc_failed);
            store_line("odd headers ", s.odd_headers, ", pool used ", s.pool_used);
            store_line("cleanups queued ", s.queued_ops, ", summary gaps ", s.summary_gaps);
        } else if (fs->state == JIM_FS_FAILED) {
            jim_fs_stats s;
            jim_fs_stats_of(fs, &s);
            store_line("mount failed: reason ", s.fail, ", objects ", s.objects);
            store_line("mount failed: pool used ", s.pool_used, ", of ", s.pool_max);
            store_line("mount failed: reads ", s.mount_reads, ", steps ", s.mount_steps);
        }
    }
    { /* E382: a block retired is said (41 went unseen: E380) */
        static uint32_t marked;
        if (fs->stats.marked_bad != marked) {
            marked = fs->stats.marked_bad;
            jim_hal_log(JIM_LOG_WARN, "store", "a block retired and marked bad");
            store_line("blocks marked bad since the start ", marked, ", programs ", fs->stats.programs);
        }
    }
    if (us >= 8000u) {
        store_line("slow step, us ", us, ", phase ", fs->state == JIM_FS_MOUNTING ? fs->phase : 100u + fs->gc_phase);
    }
}

#ifdef JIM_TEST_NAND
/* jimos-os-nandread (M6 stage 4): the NAND read and logged: the ID and status, the controller's timing as TE-BOOT
 * left it, block 4's first page and a checksum (FNV-1a) of its first 16 pages (to compare with the installed image),
 * then each block of the application area, 4-131: erased, holding data, or marked bad. Read only. A step a pass. */
static void nand_log(const char *a, uint32_t v, int digits)
{
    char line[72], n[12];
    jim_str_copy(line, sizeof line, a);
    jim_hex(n, v, digits);
    jim_str_append(line, sizeof line, n);
    jim_hal_log(JIM_LOG_INFO, "test", line);
}

static void nand_survey_step(void)
{
    static int step = -1;
    static uint8_t page[JIM_NAND_PAGE + JIM_NAND_SPARE] __attribute__((section(".sdram")));
    static uint32_t erased, used, bad;
    static char used_list[160] __attribute__((section(".sdram")));
    if (step == -1) {
        used_list[0] = 0;
        erased = used = bad = 0;
        nand_log("nand: read only; controller timing ", jim_nand_ctl(), 4);
        nand_log("nand: reset ", (uint32_t)jim_nand_reset(), 1);
        uint8_t id[5] = { 0 };
        const int r = jim_nand_read_id(id);
        nand_log("nand: id read ", (uint32_t)r, 1);
        nand_log("nand: id ", (uint32_t)id[0] << 24 | (uint32_t)id[1] << 16 | (uint32_t)id[2] << 8 | id[3], 8);
        nand_log("nand: id byte 4 ", id[4], 2);
        nand_log("nand: status ", (uint32_t)jim_nand_status(), 2);
        step = 0;
        return;
    }
    if (step == 0) { /* block 4: the installed image */
        uint32_t h = 0x811C9DC5u;
        int failed = 0;
        for (uint32_t p = 0; p < 16u && !failed; p++) {
            failed = jim_nand_read(4, p, 0, page, JIM_NAND_PAGE);
            for (uint32_t i = 0; i < JIM_NAND_PAGE && !failed; i++) {
                h = (h ^ page[i]) * 0x01000193u;
            }
            if (p == 0 && !failed) {
                nand_log("nand: block 4 page 0 bytes 0-3 ", (uint32_t)page[0] << 24 | (uint32_t)page[1] << 16 |
                                                            (uint32_t)page[2] << 8 | page[3], 8);
            }
        }
        nand_log("nand: block 4 read ", (uint32_t)failed, 1);
        nand_log("nand: block 4 pages 0-15 fnv1a ", h, 8);
        step = 4;
        return;
    }
    if (step <= 131) {
        const uint32_t b = (uint32_t)step;
        uint8_t spare1[JIM_NAND_SPARE];
        const int failed = jim_nand_read(b, 0, 0, page, JIM_NAND_PAGE + JIM_NAND_SPARE) ||
                           jim_nand_read(b, 1, JIM_NAND_PAGE, spare1, JIM_NAND_SPARE);
        int all_ff = 1; /* the data area: a block TE-BOOT wrote has ECC words in its spare, so data comes first */
        for (uint32_t i = 0; i < JIM_NAND_PAGE; i++) {
            all_ff &= page[i] == 0xFFu;
        }
        const int marked = page[JIM_NAND_PAGE] != 0xFFu || page[JIM_NAND_PAGE + 63u] != 0xFFu || spare1[63] != 0xFFu;
        if (failed) {
            nand_log("nand: read failed at block ", b, 3);
        } else if (all_ff && marked) { /* an empty block with a mark; a block with data has ECC words in its spare */
            bad++;
            nand_log("nand: marked bad: block ", b, 3);
        } else if (all_ff) {
            erased++;
        } else {
            used++;
            char n[12];
            jim_decimal(n, (int32_t)b);
            jim_str_append(used_list, sizeof used_list, " ");
            jim_str_append(used_list, sizeof used_list, n);
        }
        step++;
        if (step > 131) {
            nand_log("nand: blocks 4-131 erased ", erased, 3);
            nand_log("nand: blocks 4-131 with data ", used, 3);
            nand_log("nand: blocks 4-131 marked bad ", bad, 3);
            char line[200];
            jim_str_copy(line, sizeof line, "nand: with data:");
            jim_str_append(line, sizeof line, used_list);
            jim_hal_log(JIM_LOG_INFO, "test", line);
            step = 1000;
        }
        return;
    }
}
#endif

#ifdef JIM_TEST_NAND_DMA
/* jimos-os-nanddma (E136): the NFC's page mode against the core's path, read only. 256 pages of the storage area,
 * spread over it (every 4th a block's summary page, 63): each read whole by the core (2,112 bytes, the ECC computed in
 * software, as yaffs_format.c does) and by the page mode (8 parts by DMA2 with the NFC's ECC, then the spare by the
 * core); the bytes and the ECC compared, and the NFC's ECC against the words stored in the spare; on the summary pages
 * also the mount's read (768 bytes) both ways, timed. A page a pass. The result in the log ("nanddma:"). */
static void dma_test_line(const char *a, uint32_t v, const char *b, uint32_t w)
{
    char line[96], n[12];
    jim_str_copy(line, sizeof line, "nanddma: ");
    jim_str_append(line, sizeof line, a);
    jim_decimal(n, (int32_t)v);
    jim_str_append(line, sizeof line, n);
    jim_str_append(line, sizeof line, b);
    jim_decimal(n, (int32_t)w);
    jim_str_append(line, sizeof line, n);
    jim_hal_log(JIM_LOG_INFO, "test", line);
}

static uint32_t dma_test_us(uint32_t since)
{
    return (jim_op1_cycles() - since) / (JIM_OP1_CYCLES_PER_MS / 1000u);
}

static void nand_dma_test_step(void)
{
    enum { PAGES_TESTED = 256 };
    static uint8_t pio[JIM_NAND_PAGE + JIM_NAND_SPARE] __attribute__((section(".sdram"), aligned(4)));
    static uint8_t dma[JIM_NAND_PAGE + JIM_NAND_SPARE] __attribute__((section(".sdram"), aligned(4)));
    static int i = -1;
    static uint32_t data_bad, spare_bad, ecc_bad, stored_same, stored_differ, stored_blank, failed, first_bad;
    static uint32_t pio_us, dma_us, pio_768_us, dma_768_us, summaries;
    if (i == -1) {
        uint16_t pmap = 0;
        const int s = jim_nand_dma_state(&pmap);
        dma_test_line("page mode state ", (uint32_t)s, ", dma2 map (decimal) ", pmap);
        dma_test_line("nfc_ctl (decimal) ", jim_nand_ctl(), ", pages ", PAGES_TESTED);
        uint8_t on_stack[256]; /* the scratchpad: out of the DMA's reach, refused before any command */
        uint16_t e[2];
        const int r = jim_nand_read_parts(132, 0, 0, 1, on_stack, e, 0, 0);
        dma_test_line("stack buffer refused ", r == -1, ", state after ", (uint32_t)jim_nand_dma_state(0));
        i = 0;
        return;
    }
    if (i >= PAGES_TESTED) {
        return;
    }
    /* First the blocks in use (sequence number in page 0's spare not erased), 64 a pass; the pages tested are spread
     * over them (all blocks when none is). */
    static uint8_t used[JIM_NAND_BLOCKS / 8u] __attribute__((section(".sdram")));
    static uint32_t scanned = 132u, used_n;
    if (scanned < JIM_NAND_BLOCKS) {
        for (uint32_t end = scanned + 64u; scanned < end && scanned < JIM_NAND_BLOCKS; scanned++) {
            uint8_t s[8];
            if (!jim_nand_read(scanned, 0, JIM_NAND_PAGE, s, sizeof s) && s[0] == 0xFFu &&
                (s[4] & s[5] & s[6] & s[7]) != 0xFFu) {
                used[scanned >> 3] |= (uint8_t)(1u << (scanned & 7u));
                used_n++;
            }
        }
        if (scanned == JIM_NAND_BLOCKS) {
            dma_test_line("blocks in use ", used_n, ", of ", JIM_NAND_BLOCKS - 132u);
        }
        return;
    }
    uint32_t block = 132u + ((uint32_t)i * 997u) % (JIM_NAND_BLOCKS - 132u);
    if (used_n) {
        uint32_t want = ((uint32_t)i * 997u) % used_n;
        for (block = 132u; block < JIM_NAND_BLOCKS; block++) {
            if ((used[block >> 3] >> (block & 7u) & 1u) && want-- == 0u) {
                break;
            }
        }
    }
    const uint32_t page = (i & 3) == 0 ? 63u : ((uint32_t)i * 13u) % 63u;
    i++;
    uint16_t sw[16], hw[16];
    uint32_t t = jim_op1_cycles();
    const int pio_failed = jim_nand_read(block, page, 0, pio, JIM_NAND_PAGE + JIM_NAND_SPARE);
    pio_us += dma_test_us(t);
    for (uint32_t k = 0; k < 8u; k++) {
        jim_yaffs_hamming(pio + 256u * k, &sw[2u * k], &sw[2u * k + 1u]);
    }
    t = jim_op1_cycles();
    const int dma_failed = jim_nand_read_parts(block, page, 0, 8, dma, hw, dma + JIM_NAND_PAGE, JIM_NAND_SPARE);
    dma_us += dma_test_us(t);
    if (pio_failed || dma_failed) {
        failed++;
        if (failed == 1u) {
            dma_test_line("failed at block ", block, ", page ", page);
            dma_test_line("core failed ", pio_failed != 0, ", page mode failed ", dma_failed != 0);
        }
    } else {
        uint32_t d = 0, s = 0, e = 0;
        for (uint32_t k = 0; k < JIM_NAND_PAGE; k++) {
            d += pio[k] != dma[k];
        }
        for (uint32_t k = JIM_NAND_PAGE; k < JIM_NAND_PAGE + JIM_NAND_SPARE; k++) {
            s += pio[k] != dma[k];
        }
        for (uint32_t k = 0; k < 16u; k++) {
            e += sw[k] != hw[k];
        }
        for (uint32_t k = 0; k < 8u; k++) {
            const uint8_t *w = pio + JIM_NAND_PAGE + 32u + 4u * k;
            const uint16_t s0 = (uint16_t)(w[0] | w[1] << 8), s1 = (uint16_t)(w[2] | w[3] << 8);
            if (s0 == 0xFFFFu && s1 == 0xFFFFu) {
                stored_blank++;
            } else if (s0 == hw[2u * k] && s1 == hw[2u * k + 1u]) {
                stored_same++;
            } else {
                stored_differ++; /* a bit error the ECC would correct, or a page not TE's format */
            }
        }
        data_bad += d != 0;
        spare_bad += s != 0;
        ecc_bad += e != 0;
        if ((d || s || e) && !first_bad) {
            first_bad = block << 6 | page;
            dma_test_line("first difference at block ", block, ", page ", page);
            dma_test_line("bytes differing: data ", d, ", spare ", s);
            dma_test_line("ecc words differing ", e, ", part 0 nfc ecc0 ", hw[0]);
        }
    }
    if (page == 63u) { /* the mount's read of a summary: 768 bytes */
        summaries++;
        t = jim_op1_cycles();
        (void)jim_nand_read(block, page, 0, pio, 768u);
        pio_768_us += dma_test_us(t);
        t = jim_op1_cycles();
        (void)jim_nand_read_parts(block, page, 0, 3, dma, hw, 0, 0);
        dma_768_us += dma_test_us(t);
    }
    if (i == PAGES_TESTED) {
        const uint32_t bytes = (uint32_t)PAGES_TESTED * (JIM_NAND_PAGE + JIM_NAND_SPARE);
        dma_test_line("pages failed ", failed, ", page mode state now ", (uint32_t)jim_nand_dma_state(0));
        dma_test_line("pages differing: data ", data_bad, ", spare ", spare_bad);
        dma_test_line("pages whose ecc differs ", ecc_bad, ", of ", PAGES_TESTED);
        dma_test_line("stored ecc same ", stored_same, ", differing ", stored_differ);
        dma_test_line("stored ecc blank ", stored_blank, ", parts ", 8u * PAGES_TESTED);
        dma_test_line("whole page us: core ", pio_us / PAGES_TESTED, ", page mode ", dma_us / PAGES_TESTED);
        dma_test_line("kB/s: core ", pio_us ? bytes * 1000u / pio_us : 0, ", page mode ",
                      dma_us ? bytes * 1000u / dma_us : 0); /* 540,672 bytes: x 1000 fits 32 bits */
        dma_test_line("summary read us: core ", summaries ? pio_768_us / summaries : 0, ", page mode ",
                      summaries ? dma_768_us / summaries : 0);
    }
}
#endif

/* E380: the NAND controller's status in the log (a read). */
static __attribute__((unused)) void nand_stat_line(const char *what)
{
    char line[96], n[12];
    jim_str_copy(line, sizeof line, what);
    jim_hex(n, jim_nand_stat(), 4);
    jim_str_append(line, sizeof line, n);
    jim_str_append(line, sizeof line, ", its interrupt status ");
    jim_hex(n, jim_nand_irqstat(), 4);
    jim_str_append(line, sizeof line, n);
    jim_hal_log(JIM_LOG_INFO, "store", line);
}

#ifdef JIM_NAND_UNMARK_SET
/* jimos-os-unmark (E383; SAFETY.md S3's exception, the owner's, 2026-12-11): from RAM, once, never installed. The
 * storage is never mounted. From 8 s, a pass a block: each of the blocks listed in nand_write.c whose marks are as
 * E382's survey found them is erased and read back blank (jim_nand_unmark); every other block number is refused there
 * before any command. */
static void unmark_step(uint32_t now_ms)
{
    static uint32_t block = JIM_NAND_STORAGE_FIRST, erased, left, failed;
    static int begun;
    if (now_ms < 8000u || block > JIM_NAND_STORAGE_LAST + 1u) {
        return;
    }
    if (!begun) {
        begun = 1;
        nand_stat_line("unmark: the controller's status ");
        if (jim_nand_reset()) {
            jim_hal_log(JIM_LOG_ERROR, "store", "unmark: the NAND didn't answer its reset: nothing done");
            block = JIM_NAND_STORAGE_LAST + 2u;
            return;
        }
    }
    while (block <= JIM_NAND_STORAGE_LAST) {
        const uint32_t b = block++;
        const int r = jim_nand_unmark(b);
        if (r == -2) {
            continue; /* not listed: no command was sent */
        }
        erased += r == 0;
        left += r == 1;
        failed += r == -1;
        store_line(r == 0 ? "unmark: erased and blank, block " : r == 1 ? "unmark: left as it is, block "
                                                                        : "unmark: FAILED, marked again, block ",
                   b, ", result ", (uint32_t)(r < 0 ? 1 : 0));
        return;
    }
    store_line("unmark: done: erased ", erased, ", left ", left);
    store_line("unmark: failed and marked again ", failed, ", blocks listed ", erased + left + failed);
    block = JIM_NAND_STORAGE_LAST + 2u;
}
#endif

#if defined(JIM_DIAG_SYNTHS)
/* jimos-os-synths (E398): every synth engine in turn as the simulator's bench_instruments had it (E326; now
 * `jimos module bench`): the module's initial values, the channel's expression as it starts (no storage: nothing
 * restored), 22 s at rest, 22 s with one note (C4), 22 s with the bench's chord of eight (C3 to C5, velocity 100), each phase said in the log so the 10 s reports
 * inside it can be read out (tools/synths_report.py). The notes come as MIDI's do. Run from RAM only. */
static void diag_synths_step(uint32_t now_ms)
{
#if defined(JIM_DIAG_SYNTHS_ONLY) /* one engine, for a quick run: cmake -DJIM_SYNTHS_ONLY=org.jimos.collage */
    static const char *const ids[] = { JIM_DIAG_SYNTHS_ONLY };
#else
    static const char *const ids[] = { "org.jimos.gears",   "org.jimos.bricks", "org.jimos.sampler",
                                       "org.jimos.belt",    "org.jimos.toad",   "org.jimos.collage",
                                       "org.jimos.fabric",  "org.jimos.sink",   "org.jimos.hottub" };
#endif
    static const uint8_t chord[8] = { 48, 52, 55, 60, 64, 67, 71, 72 };
    static unsigned engine, phase;
    static uint32_t next = 8000u;
    const unsigned n = sizeof ids / sizeof ids[0];
    if (engine >= n || (int32_t)(now_ms - next) < 0 || jim_os_pending() || !jim_os_module_find(ids[n - 1u])) {
        return;
    }
    char line[48];
    jim_str_copy(line, sizeof line, ids[engine] + 10); /* the name after "org.jimos." */
    next = now_ms + 22000u;
    if (phase == 0) {
        if (jim_os_set_source(JIM_UNIT_SYNTH, jim_os_module_find(ids[engine]), 0, 0, 0, 0, 0) != 0) {
            jim_str_append(line, sizeof line, ": not loaded");
            jim_hal_log(JIM_LOG_WARN, "synths", line);
            engine++;
            next = now_ms;
            return;
        }
        jim_str_append(line, sizeof line, ": at rest");
    } else if (phase == 1) {
        jim_os_midi(0x90, 60, 100);
        jim_str_append(line, sizeof line, ": one note");
    } else if (phase == 2) {
        jim_os_midi(0x80, 60, 0);
        for (unsigned k = 0; k < 8u; k++) {
            jim_os_midi(0x90, chord[k], 100);
        }
        jim_str_append(line, sizeof line, ": eight notes");
    } else {
        for (unsigned k = 0; k < 8u; k++) {
            jim_os_midi(0x80, chord[k], 0);
        }
        jim_str_append(line, sizeof line, engine + 1u == n ? ": done, all done" : ": done");
        next = now_ms + 2000u;
    }
    jim_hal_log(JIM_LOG_INFO, "synths", line);
    phase++;
    if (phase == 4) {
        phase = 0;
        engine++;
    }
}
#endif

#if defined(JIM_DIAG_LOAD)
/* jimos-os-load: the heaviest setup there is, the audio's worst case (docs/memory.md), put a module a main-loop pass
 * once the graph has taken the one before (a put waits for the audio path). */
static void diag_load_step(void)
{
    static unsigned step;
    static const struct {
        jim_unit unit;
        unsigned place;
        const char *id; /* ADR 0018: the image's modules, loaded from its payload (no storage) */
        int insert;
    } setup[] = {
        { JIM_UNIT_SYNTH, 1u, "org.jimos.drive", 1 },  { JIM_UNIT_SYNTH, 2u, "org.jimos.eq", 1 },
        { JIM_UNIT_SYNTH, 3u, "org.jimos.delay", 1 },  { JIM_UNIT_SYNTH, 4u, "org.jimos.reverb", 1 },
        { JIM_UNIT_DRUM, 1u, "org.jimos.drive", 1 },   { JIM_UNIT_DRUM, 2u, "org.jimos.delay", 1 },
        { JIM_UNIT_MASTER, 1u, "org.jimos.eq", 1 },    { JIM_UNIT_MASTER, 2u, "org.jimos.drive", 1 },
        { JIM_UNIT_MASTER, 3u, "org.jimos.reverb", 1 }, { JIM_UNIT_SYNTH, JIM_MOD_PLACE, "org.jimos.lfo", 0 },
        { JIM_UNIT_SYNTH, JIM_MOD_PLACE + 1u, "org.jimos.lfo", 0 }, { JIM_UNIT_DRUM, JIM_NOTE_PLACE, "org.jimos.arp", 0 },
    };
    const unsigned n = sizeof setup / sizeof setup[0];
    if (step > n || jim_os_pending() || !jim_os_module_find("org.jimos.arp")) {
        return;
    }
    if (step == n) {
        int16_t arp[JIM_PARAM_COUNT];
        for (unsigned i = 0; i < JIM_PARAM_COUNT; i++) {
            arp[i] = JIM_OS_NO_VALUE;
        }
        /* the arpeggiator's parameters by index (modules/arp's jim/engines/arp.h: step 0, hold 3, length 4) */
        arp[0] = 32767; /* the shortest step */
        arp[3] = 32767; /* hold on: the notes stay */
        arp[4] = 32767; /* the longest notes: voices overlap */
        jim_os_set_values(JIM_UNIT_DRUM, JIM_NOTE_PLACE, arp);
        jim_hal_log(JIM_LOG_WARN, "load", "the heaviest setup put: jimos-os-load");
    } else if (setup[step].insert) {
        jim_os_insert(setup[step].unit, setup[step].place, jim_os_module_find(setup[step].id));
    } else {
        jim_os_put(setup[step].unit, setup[step].place, jim_os_module_find(setup[step].id));
    }
    step++;
}
#endif

/* E156: the data cache's DMA coherence at every start: an SDRAM buffer filled and read through the cache (so its
 * lines are cached), cleared by memory DMA (bulk.c invalidates), read again: zeros, or the cache served stale copies.
 * 2 KB, well under a millisecond. */
static __attribute__((unused)) void dcache_selftest(void)
{
    static uint32_t probe[512] __attribute__((section(".sdram"), aligned(32)));
    volatile uint32_t *p = probe;
    uint32_t sum = 0;
    for (unsigned i = 0; i < 512u; i++) {
        p[i] = 0xA5A50000u + i;
    }
    for (unsigned i = 0; i < 512u; i++) {
        sum += p[i]; /* the lines into the cache */
    }
    (void)sum;
    jim_op1_mdma_zero(probe, sizeof probe);
    /* and the miss handler (crash_entry.S): the RAM run's staging page is in no descriptor at start, so a read of it
     * goes through the handler and comes back (dmiss 1 at start) */
    const uint32_t misses = jim_op1_dcache_misses();
    (void)*(volatile const uint32_t *)0x02800000u;
    const int handled = jim_op1_dcache_misses() == misses + 1u;
    unsigned stale = 0;
    for (unsigned i = 0; i < 512u; i++) {
        stale += p[i] != 0u;
    }
    char line[64], n[12];
    jim_str_copy(line, sizeof line, stale ? "DMA coherence FAILED, stale words "
                                     : handled ? "on, DMA coherence ok, a miss handled, dmem "
                                               : "on, DMA coherence ok, the miss NOT counted, dmem ");
    if (stale) {
        jim_decimal(n, (int32_t)stale);
    } else {
        jim_hex(n, jim_op1_cache_dmem(), 8);
    }
    jim_str_append(line, sizeof line, n);
    jim_hal_log(stale || !handled ? JIM_LOG_ERROR : JIM_LOG_INFO, "dcache", line);
}

/* The stack (scratchpad, 4 KB, op1.ld): what was never used is still this pattern (E166: the audio interrupt runs on
 * the same stack as the main loop's drawing; an overflow ran past the scratchpad's bottom). */
#define STACK_BOTTOM 0xFFB00000u
#define STACK_PAINT 0x5AA5C33Cu

static void stack_paint(void)
{
    uint32_t sp;
    __asm__ volatile("%0 = SP;" : "=d"(sp));
    for (volatile uint32_t *w = (volatile uint32_t *)STACK_BOTTOM; (uint32_t)w < sp - 128u; w++) {
        *w = STACK_PAINT;
    }
}

/* Bytes of the stack never used since start. */
static uint32_t stack_free(void)
{
    const volatile uint32_t *w = (const volatile uint32_t *)STACK_BOTTOM;
    while ((uint32_t)w < STACK_BOTTOM + 4096u && *w == STACK_PAINT) {
        w++;
    }
    return (uint32_t)w - STACK_BOTTOM;
}

/* E198, ADR 0017: the speaker as the core decides (off while a cable is in the output jack). The amplifier's register
 * 1 (TPA2028D1 data sheet SLOS660C, Table 6, p. 27): 0x43 EN on (as started, E52), 0x03 EN off with SWS 0, "disables
 * the amplifier, but leaves all other circuits operating" (section 9.4.2, p. 25); both values TE-BOOT's (E3). Not
 * before the codec clocks: the amplifier is set up only then. */
int jim_hal_speaker(int on)
{
    if (!codec_clocked) {
        return -1;
    }
    const jim_twi_status status = jim_op1_twi_write(0x58, 0x01, on ? 0x43 : 0x03);
    log_number(on ? "speaker on, amp 0x43: " : "speaker off, amp 0x03: ", (uint32_t)status, 0);
    return status == JIM_TWI_OK ? 0 : -1;
}

static uint32_t worst_keys, worst_sensors, worst_tick; /* E92: what holds up the main loop, worst a 10 s */
static uint32_t sum_sensors, passes; /* E392: the sensors' stage in all (cycles / 256), and the passes, a 10 s */
static uint32_t idle_cycles __attribute__((section(".sdram"))); /* E203: this 10 s's: cycles idled, IDLEs, the lines up */
static uint32_t idles __attribute__((section(".sdram")));
static uint32_t idle_woke[2] __attribute__((section(".sdram")));

/* The report every 10 s (E59, E92, E99, E160, E166). Its own function, never inlined: its line buffers are on the
 * stack only while it logs, not under the main loop's drawing (tools/check_stack.py, E200). */
static void __attribute__((noinline)) report(uint32_t now_ms, uint32_t *next_report)
{
    { /* E99: each module's share of the audio time over the last second (ADR 0008), the busy ones */
        static const char *const units[JIM_UNITS] = { "synth", "drum",  "input",    "tape",
                                                      "master", "mixer", "recorder", "clock" };
        char line[320], n[12];
        jim_str_copy(line, sizeof line, "per mille:");
        for (unsigned u = 0; u < JIM_UNITS; u++) {
            for (unsigned p = 0; p < JIM_PLACES; p++) { /* the note effect and modulators too */
                const jim_module *m = jim_os_slot_module((jim_unit)u, p);
                if (!m) {
                    continue;
                }
                jim_str_append(line, sizeof line, " ");
                jim_str_append(line, sizeof line, units[u]);
                jim_str_append(line, sizeof line, "/");
                jim_str_append(line, sizeof line, m->name);
                jim_str_append(line, sizeof line, " ");
                jim_decimal(n, (int32_t)jim_os_cpu((jim_unit)u, p));
                jim_str_append(line, sizeof line, n);
            }
        }
        jim_str_append(line, sizeof line, ", all ");
        jim_decimal(n, (int32_t)jim_os_cpu_total());
        jim_str_append(line, sizeof line, n);
        jim_hal_log(JIM_LOG_INFO, "cpu", line);
    }
#ifdef JIM_TEST_BURST
    {
        char bl[60], bn[12];
        jim_str_copy(bl, sizeof bl, "burst passes ");
        jim_decimal(bn, (int32_t)burst_passes);
        jim_str_append(bl, sizeof bl, bn);
        jim_str_append(bl, sizeof bl, ", amgctl ");
        jim_hex(bn, jim_op1_sdram_amgctl(), 4);
        jim_str_append(bl, sizeof bl, bn);
        jim_hal_log(JIM_LOG_INFO, "test", bl);
        burst_passes = 0;
    }
#endif
#ifdef JIM_TEST_NMI
    {
        char nl[40], nn[12];
        jim_str_copy(nl, sizeof nl, "watchdog NMIs: ");
        jim_decimal(nn, (int32_t)jim_op1_watchdog_nmis());
        jim_str_append(nl, sizeof nl, nn);
        jim_hal_log(JIM_LOG_INFO, "test", nl);
    }
#endif
    { /* E92 */
        char line[80], n[12];
        jim_str_copy(line, sizeof line, "longest: keys ");
        jim_decimal(n, (int32_t)(worst_keys / 400u));
        jim_str_append(line, sizeof line, n);
        jim_str_append(line, sizeof line, " us, sensors ");
        jim_decimal(n, (int32_t)(worst_sensors / 400u));
        jim_str_append(line, sizeof line, n);
        jim_str_append(line, sizeof line, " us, tick ");
        jim_decimal(n, (int32_t)(worst_tick / 400u));
        jim_str_append(line, sizeof line, n);
        jim_str_append(line, sizeof line, " us, idle per mille ");
        jim_decimal(n, (int32_t)(idle_cycles / 4000000u)); /* of 10 s at 400 MHz (E203) */
        jim_str_append(line, sizeof line, n);
        jim_hal_log(JIM_LOG_INFO, "loop", line);
        jim_str_copy(line, sizeof line, "passes "); /* E392 */
        jim_decimal(n, (int32_t)passes);
        jim_str_append(line, sizeof line, n);
        jim_str_append(line, sizeof line, ", sensors per mille ");
        jim_decimal(n, (int32_t)(sum_sensors / 15625u)); /* of 10 s: 4e9 cycles / 256 / 1000 */
        jim_str_append(line, sizeof line, n);
        jim_hal_log(JIM_LOG_INFO, "loop", line);
        sum_sensors = passes = 0;
        jim_str_copy(line, sizeof line, "idles ");
        jim_decimal(n, (int32_t)idles);
        jim_str_append(line, sizeof line, n);
        jim_str_append(line, sizeof line, ", mean us ");
        jim_decimal(n, idles ? (int32_t)(idle_cycles / idles / 400u) : 0);
        jim_str_append(line, sizeof line, n);
        jim_str_append(line, sizeof line, ", lines up at waking ");
        jim_hex(n, idle_woke[0], 8);
        jim_str_append(line, sizeof line, n);
        jim_str_append(line, sizeof line, " ");
        jim_hex(n, idle_woke[1], 8);
        jim_str_append(line, sizeof line, n);
        jim_hal_log(JIM_LOG_INFO, "loop", line);
        jim_os_pass_report(); /* E306: the longest pass of these 10 s, by stage */
        worst_keys = worst_sensors = worst_tick = 0;
        idle_cycles = idles = idle_woke[0] = idle_woke[1] = 0;
    } /* E59: the audio's state every 10 s: blocks rendered, late, loudest sample */
    *next_report = now_ms + 10000;
    char line[256], n[12];
    jim_str_copy(line, sizeof line, "rendered ");
    jim_decimal(n, (int32_t)jim_op1_audio_rendered());
    jim_str_append(line, sizeof line, n);
    jim_str_append(line, sizeof line, " late ");
    jim_decimal(n, (int32_t)jim_op1_audio_late());
    jim_str_append(line, sizeof line, n);
    jim_str_append(line, sizeof line, " peak ");
    jim_hex(n, jim_op1_audio_peak(), 8);
    jim_str_append(line, sizeof line, n);
    uint32_t worst, mean;
    jim_op1_audio_load(&worst, &mean);
    jim_str_append(line, sizeof line, " cpu ");
    jim_decimal(n, (int32_t)mean);
    jim_str_append(line, sizeof line, n);
    jim_str_append(line, sizeof line, "/");
    jim_decimal(n, (int32_t)worst);
    jim_str_append(line, sizeof line, n);
    jim_str_append(line, sizeof line, " permille");
    jim_str_append(line, sizeof line, " dmiss ");
    jim_decimal(n, (int32_t)jim_op1_dcache_misses()); /* E156: data CPLB misses since start */
    jim_str_append(line, sizeof line, n);
    { /* E376: of them, the core's into the module arena and the modules' beyond their four windows */
        uint32_t core_misses, module_misses;
        jim_op1_dcache_miss_kinds(&core_misses, &module_misses);
        jim_str_append(line, sizeof line, " (arena ");
        jim_decimal(n, (int32_t)core_misses);
        jim_str_append(line, sizeof line, n);
        jim_str_append(line, sizeof line, ", windows ");
        jim_decimal(n, (int32_t)module_misses);
        jim_str_append(line, sizeof line, n);
        jim_str_append(line, sizeof line, ")");
    }
    { /* E236: where the last two were taken (their PCs: cache.c's jim_op1_dcplb_recent) */
        extern uint32_t jim_op1_dcplb_recent[16];
        const uint32_t at = jim_op1_dcache_misses();
        for (uint32_t k = 1; k <= 2u; k++) {
            jim_str_append(line, sizeof line, k == 1u ? " at " : ",");
            jim_hex(n, jim_op1_dcplb_recent[(at - k) & 15u], 8);
            jim_str_append(line, sizeof line, n);
        }
    }
    jim_str_append(line, sizeof line, " stat ");
    jim_hex(n, *(volatile uint16_t *)0xFFC00830u, 4);
    jim_str_append(line, sizeof line, n);
    jim_str_append(line, sizeof line, " dma ");
    jim_hex(n, *(volatile uint16_t *)0xFFC00D30u, 4);
    jim_str_append(line, sizeof line, n);
    jim_str_append(line, sizeof line, " draw ");
    {
        char fl[224];
        jim_hal_op1_frames_line(fl, (int)sizeof fl);
        jim_hal_log(JIM_LOG_INFO, "display", fl); /* E160 */
        char sn[12];
        jim_str_copy(fl, (int)sizeof fl, "least free bytes ");
        jim_decimal(sn, (int32_t)stack_free());
        jim_str_append(fl, (int)sizeof fl, sn);
        jim_hal_log(JIM_LOG_INFO, "stack", fl); /* E166 */
    }
    const uint32_t scene = jim_hal_op1_draw_at_max_us();
    jim_decimal(n, (int32_t)jim_hal_op1_present_max_us());
    jim_str_append(line, sizeof line, n);
    jim_str_append(line, sizeof line, " (scene ");
    jim_decimal(n, (int32_t)scene);
    jim_str_append(line, sizeof line, n);
    jim_str_append(line, sizeof line, " us, ");
    jim_decimal(n, (int32_t)jim_hal_op1_blocks_at_max()); /* E89: blocks copied by that present */
    jim_str_append(line, sizeof line, n);
    jim_str_append(line, sizeof line, " blocks)");
    { /* E80: the input's loudest sample since the last report (Q15), and blocks read while being written */
        const int in = jim_op1_audio_input_peak();
        jim_str_append(line, sizeof line, " in ");
        jim_hex(n, in < 0 ? 0u : (uint32_t)in, 4);
        jim_str_append(line, sizeof line, n);
        jim_str_append(line, sizeof line, "/");
        jim_decimal(n, (int32_t)jim_op1_audio_input_late());
        jim_str_append(line, sizeof line, n);
        jim_str_append(line, sizeof line, " @");
        jim_decimal(n, (int32_t)jim_op1_audio_input_phase());
        jim_str_append(line, sizeof line, n);
    }
    jim_str_append(line, sizeof line, " ppi ");
    jim_hex(n, jim_op1_display_status() & 0xFFFFu, 4);
    jim_str_append(line, sizeof line, n);
    jim_hal_log(JIM_LOG_INFO, "audio", line);
}

/* The panel as set up at start (the loop's standby turns it off and on). */
static jim_op1_panel_result panel;
static int from_ram; /* started by a run from RAM (E45), not by TE-BOOT */

/* E200: main is three parts so that only what is running holds the stack: the start-up's log buffers are gone before
 * the loop draws its first frame (tools/check_stack.py). */
static int __attribute__((noinline)) start(void)
{
    stack_paint();
    /* E95: the instruction cache first, for the code in SDRAM (op1.ld's .text_sdram, main among it). It is off at
     * every reset, and turned off before every restart and hand-over (restart.c, ramrun.c). */
    const uint32_t imem_at_start = jim_op1_cache_imem();
    jim_op1_watchdog_nmi(); /* first: a hang's reset must find the cache off (op1_restart.h) */
    jim_op1_cache_on();
#if !defined(JIM_DIAG_NO_DCACHE)
    jim_op1_dcache_on(); /* E156: after crt0 cleared .bss and .sdram_bss (in SDRAM now), before anything is cached */
#endif
#if JIM_TEST_BURST == 2
    jim_op1_sdram_core_first(); /* jimos-os-bursttest's comparison run: the reset value's order, core first */
#else
    jim_op1_sdram_dma_first(); /* E103: the panel's video before the core on SDRAM, as the stock application runs */
#endif
    /* Loaded from RAM by an earlier image (E45)? Then the clocks are set and the panel is up and streaming this
     * very frame buffer (in .persist): skip both, and feed the watchdog the loader armed. */
    jim_crash_init(); /* E69: how the last run ended, and the exception vectors */
    static jim_op1_ramrun_handoff handoff;
    const int warm = jim_op1_ramrun_handoff_take(&handoff);
    from_ram = warm;
    if (warm) {
        panel.script = handoff.script;
    } else {
        static jim_op1_clocks clocks;
        jim_op1_clocks_as_te_boot(&clocks); /* 400 MHz core (E21) */
        if (jim_op1_panel_init(&panel, 0, frame) != 0) {
            return 2; /* the panel is not set up: no frame may be sent to it (SAFETY.md S8) */
        }
    }
    const jim_op1_screen screen = jim_op1_display_screen(panel.script);
    if (screen.width == 0) {
        return 2;
    }
#if !defined(JIM_DIAG_NO_DCACHE)
    dcache_selftest(); /* E156 */
#endif
    jim_op1_twi_bus_clear(); /* E153: as TE-BOOT at every start; a RAM run's start doesn't pass through TE-BOOT */
    jim_hal_op1_init(frame, frame2, screen);
    { /* the slot graph (ADR 0008, E99): memory for effects added at run time, and the effects the browser offers */
        /* ADR 0009: the SDRAM above the RAM-run loader, to 64 MB (op1.ld's .slow): samples, the recorder, delay
         * lines; it was 2 MB in .sdram */
        /* ADR 0019 (E221): less SDRAM's last 4 MB (0x03C00000), the isolation arena (isolate_ops.c; op1.ld checks) */
        /* E286: its last 6 MB a region of its own, exactly the album's share (core/os/src/memory.c's roles: the share
         * goes to the region it fits most tightly), so that SDRAM's 4 MB page at 0x03800000 is whole inside the
         * share: the page an isolated recorder is lent (isolate.c). A different share size still works: the share
         * lands elsewhere and an isolated recorder gets memory of its own instead. */
#define ALBUM_SHARE_BYTES 0x00600000u
        static uint8_t slow[0x013F0000u - STORE_INDEX_BYTES - STORE_QUEUE_BYTES - 0x00400000u - ALBUM_SHARE_BYTES]
            __attribute__((section(".slow.1pool"), aligned(32)));
        static uint8_t album_share[ALBUM_SHARE_BYTES] __attribute__((section(".slow.2album"), aligned(32)));
        jim_os_memory(fast_a, sizeof fast_a, slow, sizeof slow); /* E156: bank A2 is the data cache now */
        jim_os_memory_big_more(album_share, sizeof album_share);
        /* ADR 0011: the storage mounts in the main loop, a step a pass (store_service) */
#if defined(JIM_DIAG_NO_STORE)
        jim_hal_log(JIM_LOG_WARN, "store", "not mounted: jimos-os-nostore");
        if (0) /* the storage's code still referenced, never run */
#endif
        { /* E200: which step failed, said apart (seen once, on the RAM run after one that never came back on USB) */
            /* E380: the controller as the image before left it (a run from RAM: nothing resets it), before a command */
            nand_stat_line("the controller's status at start ");
            if (jim_nand_reset()) {
                jim_hal_log(JIM_LOG_WARN, "store", "no storage: the NAND didn't answer its reset (timed out)");
                { /* E376: what the controller says then (seen on runs from RAM: E200, E362) */
                    uint16_t pmap = 0;
                    const int dma = jim_nand_dma_state(&pmap);
                    char line[96], n[12];
                    jim_str_copy(line, sizeof line, "no storage: the controller's status ");
                    jim_hex(n, jim_nand_stat(), 4);
                    jim_str_append(line, sizeof line, n);
                    jim_str_append(line, sizeof line, " control ");
                    jim_hex(n, jim_nand_ctl(), 4);
                    jim_str_append(line, sizeof line, n);
                    jim_str_append(line, sizeof line, " page mode state ");
                    jim_decimal(n, dma);
                    jim_str_append(line, sizeof line, n);
                    jim_str_append(line, sizeof line, " dma2 map ");
                    jim_hex(n, pmap, 4);
                    jim_str_append(line, sizeof line, n);
                    jim_hal_log(JIM_LOG_WARN, "store", line);
                }
            } else if (jim_op1_store_begin((jim_fs_flash){ store_read, store_erase, store_program, store_mark_bad, 0,
                                                           store_read_parts },
                                           store_index, sizeof store_index, store_queue, sizeof store_queue)) {
                jim_hal_log(JIM_LOG_WARN, "store", "no storage: the filesystem didn't start (its index or queue too small)");
            } else {
                store_begun = 1;
            }
        }
        uint32_t scratch_bytes;
        void *scratch = jim_hal_op1_idle_scratch(&scratch_bytes);
        jim_os_idle_scratch(scratch, scratch_bytes); /* E101: idle()'s FFTs in L1, not SDRAM */
        static uint64_t audio_scratch[1024 / 8]; /* ADR 0009: process()'s shared scratch (the reverb's bursts), L1 */
        jim_os_audio_scratch(audio_scratch, sizeof audio_scratch);
        /* ADR 0009: the synth's L1 joins the fast arena; the core places sources there at run time (the browser) */
        jim_os_memory_fast_more(fast_b, sizeof fast_b);
#ifdef JIM_TEST_TAPESTORE
        jim_os_memory_big_more(jim_op1_bulk + TAPESTORE_TEST_BYTES, JIM_OP1_BULK_BYTES - TAPESTORE_TEST_BYTES);
#else
        jim_os_memory_big_more(jim_op1_bulk, JIM_OP1_BULK_BYTES); /* 27 MB below the code (E235): cleared as given */
#endif
    }
    { /* ADR 0018: no module is linked into the image. Its default set is a payload of module files (seed.S, made by
       * tools/mkseed.py from the image's own build; none in jimos-os-empty), written into the storage's modules folder
       * on the first start of a new set (the seed rules), and read from there with the rest. The platform names no
       * module: the core fills each fixed place with the first installed module of its kind (ADR 0018) */
        extern const uint8_t jim_seed_payload[] __attribute__((weak));
        extern const uint8_t jim_seed_payload_end[] __attribute__((weak));
        if (jim_seed_payload && (uintptr_t)jim_seed_payload_end > (uintptr_t)jim_seed_payload) {
            jim_os_module_payload(jim_seed_payload, (uint32_t)(jim_seed_payload_end - jim_seed_payload));
        }
    }
    /* The safe area (jim/ui.h): on the Samsung panel, measured with the safe-area finder on the test unit (E42):
     * columns 0-316 and rows 0-146 visible; the bezel hides columns 317-319 and rows 147-159. Other panels: all
     * of it, until measured. */
    const jim_rect safe = { 0, 0, panel.script == 'S' ? 317 : screen.width, panel.script == 'S' ? 147 : screen.height };
    { /* ADR 0018: module files' code and data go after the image's code in SDRAM (op1.ld's sdram_code, to 1 MB): a
       * CALL reaches the core's L1 code from there (pcrel25m2, -16,777,216 to 16,777,214 bytes: PRM rev 2.2 p. 7-8, "CALL"; E215) */
        extern char __text_sdram_end[], __sdram_code_end[];
        jim_os_module_setup(__text_sdram_end, (uint32_t)(__sdram_code_end - __text_sdram_end), jim_exports,
                            jim_export_count, jim_op1_icache_written);
    }
    jim_op1_isolation_start(); /* ADR 0019: module files without privileges run isolated (isolate_ops.c) */
    jim_os_splash(1); /* the start screen until the setup is back from the store (the owner, 2026-12-06) */
    jim_os_start(screen.width, screen.height, safe, 0);
    {
        char line[32], n[8];
        jim_str_copy(line, sizeof line, "SWRST at start ");
        jim_hex(n, jim_crash_swrst(), 4);
        jim_str_append(line, sizeof line, n);
        jim_hal_log(JIM_LOG_INFO, "crash", line);
    }
    if (jim_crash_switched_off()) { /* E155 */
        char line[64], n[12];
        jim_str_copy(line, sizeof line, "the last run ended at the power switch, s ");
        jim_decimal(n, (int32_t)(jim_crash_switched_off() / 1000u));
        jim_str_append(line, sizeof line, n);
        jim_hal_log(JIM_LOG_INFO, "crash", line);
    }
    static jim_crash_record crashed;
    if (jim_crash_take(&crashed)) { /* E69: the last run crashed: say so in the log and on screen */
        static char lines[JIM_OS_CRASH_LINES][48];
        const int count = jim_crash_describe(&crashed, lines, JIM_OS_CRASH_LINES);
        const char *shown[JIM_OS_CRASH_LINES];
        for (int i = 0; i < count; i++) {
            jim_hal_log(JIM_LOG_ERROR, "crash", lines[i]);
            shown[i] = lines[i];
        }
        jim_os_crash(shown, count);
    }

    jim_op1_usb_set_string(JIM_OP1_USB_MANUFACTURER, "JimOS");
    /* No version in the name (the owner, 2026-12-11): the computer keeps a MIDI device's name from the first time it
     * saw it, so a versioned name goes stale ("JimOS 0.1.0" under 0.1.6). The version is on the status page and in
     * the log. */
    jim_op1_usb_set_string(JIM_OP1_USB_PRODUCT, "JimOS");
    measure_codec(panel.script); /* the codec set up and its clock checked (50 ms), outputs off until it clocks (E62) */
    if (codec_clocked) {
        /* E57, E59b: the codec clocks: its outputs on (headphones at -24 dB, R6 all on), the speaker amplifier as
         * the stock firmware enables it (E52: register 1 0x23, then 0x43), and only then the audio's transmit side,
         * as the stock firmware orders it. */
        log_number("outputs on: ", (uint32_t)jim_op1_codec_outputs_on(), 0);
        log_number("amplifier 0x23: ", (uint32_t)jim_op1_twi_write(0x58, 0x01, 0x23), 0);
        log_number("amplifier 0x43: ", (uint32_t)jim_op1_twi_write(0x58, 0x01, 0x43), 0);
        { /* E209: the FM receiver (an Si47xx at 0x11, E208), powered (0x09 register 1, E54) and out of reset (0x27 GP5,
           * E44): its status byte by a bare read, nothing written. 0x80 is CTS: ready for a command. */
            uint8_t radio = 0;
            const jim_twi_status got = jim_op1_twi_status_read(0x11, &radio, 1);
            log_number(got == JIM_TWI_OK ? "radio: status " : "radio: no answer, I2C status ",
                       got == JIM_TWI_OK ? radio : (uint32_t)got, got == JIM_TWI_OK);
        }
#if defined(JIM_TEST_RADIO)
        jim_op1_radio_power(1); /* E210, E213: jimos-os-radiotest: the radio on from the start, tuned to 90.3 MHz */
        (void)jim_op1_radio_tune(9030);
        (void)jim_op1_line_source(1); /* the B0 write both ways once (the panel's bits kept), the line from the radio */
        (void)jim_op1_line_source(0);
#endif
        log_number("mic in: ", (uint32_t)jim_op1_codec_mic_in(), 0); /* E80: the mic to the ADC */
        jim_op1_wait_cycles(50u * JIM_OP1_CYCLES_PER_MS);
    }
    jim_op1_audio_start(); /* E48: samples to SPORT0 */
    if (warm) {
        char line[40], n[12];
        jim_str_copy(line, sizeof line, "running from RAM, load ");
        jim_decimal(n, (int32_t)handoff.loads);
        jim_str_append(line, sizeof line, n);
        jim_hal_log(JIM_LOG_INFO, "ramrun", line);
    }
    {
        /* E88: how L1 is configured as this image runs (reads only): the instruction and data banks' second halves
         * are SRAM unless IMEM_CONTROL's IMC (bit 2) or DMEM_CONTROL's DMC (bits 2-3) make them cache. E95: as
         * found at start, then as this image set it (the cache on). */
        char line[64], n[12];
        jim_str_copy(line, sizeof line, "imem ");
        jim_hex(n, imem_at_start, 8);
        jim_str_append(line, sizeof line, n);
        jim_str_append(line, sizeof line, " -> ");
        jim_hex(n, jim_op1_cache_imem(), 8);
        jim_str_append(line, sizeof line, n);
        jim_str_append(line, sizeof line, " dmem ");
        jim_hex(n, *(volatile uint32_t *)0xFFE00004u, 8);
        jim_str_append(line, sizeof line, n);
        jim_hal_log(JIM_LOG_INFO, "l1", line);
        /* E95: the code in SDRAM as built? Whatever loaded it (TE-BOOT, or a RAM run) left it intact. */
        uint32_t sum, bytes;
        const int intact = jim_op1_text_sdram_check(&sum, &bytes);
        jim_str_copy(line, sizeof line, "code in SDRAM: ");
        jim_decimal(n, (int32_t)bytes);
        jim_str_append(line, sizeof line, n);
        jim_str_append(line, sizeof line, " bytes, checksum ");
        jim_hex(n, sum, 8);
        jim_str_append(line, sizeof line, n);
        jim_str_append(line, sizeof line, intact > 0 ? ", intact" : intact == 0 ? ", CHANGED since built" : "");
        jim_hal_log(intact == 0 ? JIM_LOG_ERROR : JIM_LOG_INFO, "l1", line);
        /* ADR 0009: the SDRAM's size as TE-BOOT set the controller up (EBIU_SDBCTL, HRM p7-61: EBSZ bits 3-1, 010
         * 64 MB, table 7-5 p7-26); read only. The slow arena's second part (op1.ld's .slow) assumes 64 MB. */
        const uint16_t sdbctl = *(volatile uint16_t *)0xFFC00A14u;
        jim_str_copy(line, sizeof line, "sdram: EBIU_SDBCTL ");
        jim_hex(n, sdbctl, 4);
        jim_str_append(line, sizeof line, n);
        jim_str_append(line, sizeof line, ((sdbctl >> 1) & 7u) == 2u ? ", 64 MB" : ", NOT 64 MB");
        jim_hal_log(((sdbctl >> 1) & 7u) == 2u ? JIM_LOG_INFO : JIM_LOG_ERROR, "sdram", line);
        /* E152: what sets memory DMA's speed, read only, so a start from NAND and a RAM run can be compared (a 31 MB
         * clear took 1.12 s from one, 0.47 s from the other): EBIU_SDGCTL (HRM p7-66), EBIU_SDRRC (p7-59),
         * EBIU_AMGCTL (p7-20), DMA_TC_PER (p6-94), PLL_CTL and PLL_DIV (p18-27). */
        static const struct {
            const char *name;
            uint32_t at;
            uint8_t wide;
        } regs[] = { { " SDGCTL ", 0xFFC00A10u, 1 }, { " SDRRC ", 0xFFC00A18u, 0 }, { " AMGCTL ", 0xFFC00A00u, 0 },
                     { " TC_PER ", 0xFFC00B0Cu, 0 }, { " PLL_CTL ", 0xFFC00000u, 0 }, { " PLL_DIV ", 0xFFC00004u, 0 } };
        char timing[112];
        jim_str_copy(timing, sizeof timing, "timing:");
        for (unsigned i = 0; i < sizeof regs / sizeof regs[0]; i++) {
            const uint32_t v = regs[i].wide ? *(volatile uint32_t *)regs[i].at : *(volatile uint16_t *)regs[i].at;
            jim_str_append(timing, sizeof timing, regs[i].name);
            jim_hex(n, v, regs[i].wide ? 8 : 4);
            jim_str_append(timing, sizeof timing, n);
        }
        jim_hal_log(JIM_LOG_INFO, "sdram", timing);
    }
    jim_op1_usb_on_vendor_in(vendor_in); /* the log: jimos log (E37) */
    jim_op1_usb_on_vendor_out(vendor_out); /* images to run from RAM (jimos run, E45), input events (jimos do, E61) */
    jim_op1_ramrun_set_script(panel.script);
    jim_op1_usb_midi(jim_os_midi); /* M7: USB MIDI, the host's notes to the OS */
    jim_op1_usb_high_speed(1); /* the USB plan's step 5 (E182, E185): high speed, full speed the fallback */
    jim_op1_usb_start();
    jim_op1_usb_interrupt_start(); /* the USB plan's step 1: start of frame and reset by interrupt (IVG10) */
#if defined(JIM_USB_AUDIO_TEST)
    jim_op1_usb_audio_test(1); /* jimos-os-usbtest: a frame count instead of the master */
#endif
    jim_hal_log(JIM_LOG_INFO, "usb", "started: JimOS 1209:0001");
    jim_keys_init(); /* the keys and encoders (E39) */
    jim_accel_start(); /* the accelerometer, set up as the stock firmware does (E79) */
    if (!warm) {
        jim_op1_watchdog_start(); /* E69: a hang restarts the unit (a RAM run has the loader's already) */
    }
#ifdef JIM_TEST_ISOLATE
    jim_op1_isolate_test_init(); /* E220: isolated calls, measured, and bad modules caught */
#endif
#ifdef JIM_TEST_NMI
    /* jimos-os-nmitest (E95): the watchdog unfed, its NMI only counted (no reset): does the NMI come, and run its
     * handler, with the instruction cache on? Logged every 10 s with the audio line. Never installed. */
    jim_op1_watchdog_nmi_count_only();
    jim_op1_watchdog_start(); /* 8 s, then every 2 s */
    jim_hal_log(JIM_LOG_WARN, "test", "watchdog unfed on purpose: its NMI should be counted every 2 s");
#endif
#ifdef JIM_TEST_HANG
    /* jimos-os-hangtest (E45, E95): stop feeding the watchdog, so its NMI must turn the cache off and restart the unit
     * into the installed image. Only for testing that safety net, by a RAM run. The flag keeps the main loop in the
     * image, as in a real hang (E95: an image whose main loop the compiler had dropped, never run either way, didn't
     * come back from the reset; why is open). */
    jim_hal_log(JIM_LOG_WARN, "test", "hanging on purpose: the watchdog should restart the unit");
    static volatile int hung = 1;
    while (hung) {
    }
#endif
    return 0;
}

/* E361: a run from RAM the computer never configured (E343: twice, the bus live, the image running, nothing from the
 * Mac) asks it again: disconnected and connected afresh at 15 s, and at 30 s, still nothing, it restarts into the
 * installed image (as the restart request does, E34), which a power-on's enumeration has always found. Only from
 * RAM (a developer's run, a computer at the other end) and only while starts of frame come (a live bus). */
static void __attribute__((noinline)) rejoin_check(uint32_t now_ms)
{
    static uint8_t step; /* 0 waiting, 1 reconnected, 2 configured once: done */
    if (!from_ram || step == 2) {
        return;
    }
    if (jim_op1_usb_midi_ready() || jim_op1_usb_disk_ready()) {
        step = 2;
        return;
    }
    if (!(jim_hal_usb_power() & JIM_HAL_USB_COMPUTER)) {
        return; /* no starts of frame: no computer to answer */
    }
    if (step == 0 && now_ms >= 15000u) {
        step = 1;
        jim_hal_log(JIM_LOG_WARN, "usb", "not configured 15 s after a run from RAM: connecting again");
        jim_op1_usb_reconnect();
    } else if (step == 1 && now_ms >= 30000u) {
        jim_hal_log(JIM_LOG_WARN, "usb", "still not configured: restarting into the installed image");
        jim_op1_restart();
    }
}

/* USB each pass: the keyboard's notes out as MIDI, and every 10 s the stream and MIDI counts (E128, E184-E188). Its
 * own function, never inlined: its line buffers are on the stack only while it runs (tools/check_stack.py, E200). */
static void __attribute__((noinline)) usb_pass(uint32_t now_ms)
{
    uint8_t m[3];
    static uint32_t queued, dropped;
    while (jim_os_midi_out(m)) {
        if (jim_op1_usb_midi_send(m)) {
            dropped++; /* no host configured, or not reading */
        } else {
            queued++;
        }
    }
    static int speed_logged = -1;
    static uint32_t speed_at;
    if (now_ms - speed_at >= 1000u) { /* the speed the last bus reset negotiated, when it changes */
        speed_at = now_ms;
        const int high = jim_op1_usb_speed_high();
        if (high != speed_logged) {
            speed_logged = high;
            jim_hal_log(JIM_LOG_INFO, "usb", high ? "speed: high (HS_MODE 1)" : "speed: full (HS_MODE 0)");
        }
    }
    static uint32_t sof_logged_at, sof_was;
    if (now_ms - sof_logged_at >= 10000u) { /* frames a second by the controller's frame number: 1000 with a computer
                                             * there, at either speed (E390; it was the start of frame's interrupts) */
        const uint32_t sof = jim_op1_usb_sof_count(0);
        if (sof_logged_at) {
            char line[96], n[12];
            jim_str_copy(line, sizeof line, "frames a second ");
            jim_decimal(n, (int32_t)((sof - sof_was) * 1000u / (now_ms - sof_logged_at)));
            jim_str_append(line, sizeof line, n);
            jim_str_append(line, sizeof line, ", longest wait us "); /* E361: of a start of frame, while they interrupt */
            jim_decimal(n, (int32_t)(jim_op1_usb_sof_gap_take() / 400u));
            jim_str_append(line, sizeof line, n);
            jim_str_append(line, sizeof line, ", tx others "); /* E386 */
            jim_decimal(n, (int32_t)jim_op1_usb_tx_others());
            jim_str_append(line, sizeof line, n);
            jim_hal_log(JIM_LOG_INFO, "usb", line);
        }
        uint32_t a[6];
        jim_op1_usb_audio_stats(a);
        static uint32_t packets_was;
        if (a[0] || a[1] != packets_was) { /* step 2: the stream to the computer, while it runs */
            static const char *const names[6] = { "audio out: streaming ", ", packets ", ", shortened ",
                                                  ", lengthened ", ", empty ", ", underruns " };
            char line[128], n[12];
            line[0] = 0;
            for (int i = 0; i < 6; i++) {
                jim_str_append(line, sizeof line, names[i]);
                jim_decimal(n, (int32_t)a[i]);
                jim_str_append(line, sizeof line, n);
            }
            jim_hal_log(JIM_LOG_INFO, "usb", line);
            packets_was = a[1];
        }
        uint32_t b[6];
        jim_op1_usb_audio_in_stats(b);
        static uint32_t in_was;
        if (b[0] || b[1] != in_was) { /* E186: the stream from the computer, while it runs */
            static const char *const names[6] = { "audio in: streaming ", ", packets ", ", dropped ",
                                                  ", short ", ", feedback q14 ", ", waiting " };
            char line[128], n[12];
            line[0] = 0;
            for (int i = 0; i < 6; i++) {
                jim_str_append(line, sizeof line, names[i]);
                jim_decimal(n, (int32_t)b[i]);
                jim_str_append(line, sizeof line, n);
            }
            jim_hal_log(JIM_LOG_INFO, "usb", line);
            in_was = b[1];
        }
        sof_logged_at = now_ms;
        sof_was = sof;
    }
    { /* E188: the screen stream's frames and costs, every 10 s while it sends */
        static uint32_t at, frames_was, isr_was, copy_was, dropped_was, copy_ticks_was, send_ticks_was;
        if (now_ms - at >= 10000u) {
            uint32_t isr;
            const uint32_t frames = jim_op1_usb_screen_frames(&isr), copy = jim_hal_op1_screen_stream_cycles();
            if (at && frames != frames_was) {
                const uint32_t n = frames - frames_was;
                char line[160], d[12];
                jim_str_copy(line, sizeof line, "screen stream: frames ");
                jim_decimal(d, (int32_t)n);
                jim_str_append(line, sizeof line, d);
                jim_str_append(line, sizeof line, ", dropped ");
                jim_decimal(d, (int32_t)(jim_hal_op1_screen_stream_dropped() - dropped_was));
                jim_str_append(line, sizeof line, d);
                jim_str_append(line, sizeof line, ", copy/send ticks a frame ");
                jim_decimal(d, (int32_t)((jim_hal_op1_screen_stream_ticks() - copy_ticks_was) / n));
                jim_str_append(line, sizeof line, d);
                jim_str_append(line, sizeof line, "/");
                jim_decimal(d, (int32_t)((jim_op1_usb_screen_send_ticks() - send_ticks_was) / n));
                jim_str_append(line, sizeof line, d);
                jim_str_append(line, sizeof line, ", start us a frame ");
                jim_decimal(d, (int32_t)((copy - copy_was) / n / JIM_OP1_CYCLES_PER_US));
                jim_str_append(line, sizeof line, d);
                jim_str_append(line, sizeof line, ", sending us a frame ");
                jim_decimal(d, (int32_t)((isr - isr_was) / n / JIM_OP1_CYCLES_PER_US));
                jim_str_append(line, sizeof line, d);
                jim_hal_log(JIM_LOG_INFO, "usb", line);
            }
            at = now_ms;
            frames_was = frames;
            isr_was = isr;
            copy_was = copy;
            dropped_was = jim_hal_op1_screen_stream_dropped();
            copy_ticks_was = jim_hal_op1_screen_stream_ticks();
            send_ticks_was = jim_op1_usb_screen_send_ticks();
        }
    }
    static int ready_logged;
    if (jim_op1_usb_midi_ready() != ready_logged) {
        ready_logged = jim_op1_usb_midi_ready();
        jim_hal_log(JIM_LOG_INFO, "usb", ready_logged ? "MIDI configured by the host" : "MIDI unconfigured");
    }
    static uint32_t logged_at;
    if (now_ms - logged_at >= 10000u && (queued || dropped || jim_op1_usb_midi_count(0))) {
        logged_at = now_ms;
        char line[80], n[12];
        jim_str_copy(line, sizeof line, "MIDI: queued ");
        jim_decimal(n, (int32_t)queued);
        jim_str_append(line, sizeof line, n);
        jim_str_append(line, sizeof line, " sent ");
        jim_decimal(n, (int32_t)jim_op1_usb_midi_count(1));
        jim_str_append(line, sizeof line, n);
        jim_str_append(line, sizeof line, " dropped ");
        jim_decimal(n, (int32_t)dropped);
        jim_str_append(line, sizeof line, n);
        jim_str_append(line, sizeof line, " received ");
        jim_decimal(n, (int32_t)jim_op1_usb_midi_count(0));
        jim_str_append(line, sizeof line, n);
        jim_hal_log(JIM_LOG_INFO, "usb", line);
    }
}

/* E203: the core idles at the end of a main-loop pass until the next interrupt (IDLE: PGR rev 2.2 p16-2; any
 * interrupt wakes it, SIC_IWR's default: HRM rev 1.2 p5-6), instead of polling again at once. Only when the audio
 * interrupt is running (it wakes the core every 0.73 ms: nothing waits longer than that) and no USB host is there (no
 * start of frame for 20 ms): on USB the unit is powered, and its transfers are served by the main loop. No clock or
 * voltage changes (those need PLL_CTL and VR_CTL: not touched). jimos-os-idletest idles with a host too. */
static void idle_pass(uint32_t now_ms)
{
    static uint32_t seen[4] __attribute__((section(".sdram"))); /* the start of frame, its ms, the audio's, its ms */
    uint32_t sof_seen = seen[0], sof_at = seen[1], audio_seen = seen[2], audio_at = seen[3];
    const uint32_t sof = jim_op1_usb_sof_count(0), rendered = jim_op1_audio_rendered();
    if (sof != sof_seen) {
        sof_seen = sof;
        sof_at = now_ms;
    }
    if (rendered != audio_seen) {
        audio_seen = rendered;
        audio_at = now_ms;
    }
    seen[0] = sof_seen, seen[1] = sof_at, seen[2] = audio_seen, seen[3] = audio_at;
#if !defined(JIM_TEST_IDLE_ALWAYS)
    if (now_ms - sof_at < 20u) {
        return; /* a host on USB */
    }
#else
    (void)sof_at;
#endif
    if (now_ms - audio_at > 6u) {
        return; /* the audio interrupt (a block every 2.9 ms) isn't running: nothing sure to wake the core */
    }
#if defined(JIM_TEST_IDLE_AB)
    { /* E207: jimos-os-idleab: idle in even 2-minute windows only, the gauge's count read fresh at each window's start,
       * so one stretch on battery measures the current with and without it, the screen and battery the same */
        static uint32_t window = 0xFFFFFFFFu;
        const uint32_t w = now_ms / 120000u;
        if (w != window) {
            window = w;
            jim_gauge_reading r;
            jim_gauge_read(&r);
            char line[64], n[12];
            jim_str_copy(line, sizeof line, "idle test: window ");
            jim_decimal(n, (int32_t)w);
            jim_str_append(line, sizeof line, n);
            jim_str_append(line, sizeof line, (w & 1u) ? ", idle off, count " : ", idle on, count ");
            jim_hex(n, r.ok ? r.count : 0xFFFFFFFFu, 4);
            jim_str_append(line, sizeof line, n);
            jim_hal_log(JIM_LOG_INFO, "battery", line);
        }
        if (w & 1u) {
            return;
        }
    }
#endif
    /* Only the interrupts JimOS serves may wake it: SIC_IWR as SIC_IMASK, set again when the mask changes. By default
     * every line wakes the core (HRM rev 1.2 p5-6), and the panel's video keeps lines up that nothing serves (PPI
     * error 6, DMA0 15, timers 0 and 1 at 32 and 33, the NFC's status 48: the data sheet's interrupt table), so IDLE
     * returned at once (E203: 6,000 a second, under 1 us each). Written with interrupts off, as the manual asks. */
    static uint32_t iwr_for[2] __attribute__((section(".sdram"))); /* zeroed: set at the first IDLE */
    if (SIC_IMASK0 != iwr_for[0] || SIC_IMASK1 != iwr_for[1]) {
        uint32_t mask;
        __asm__ volatile("CLI %0;" : "=d"(mask));
        iwr_for[0] = SIC_IMASK0;
        iwr_for[1] = SIC_IMASK1;
        SIC_IWR0 = iwr_for[0];
        SIC_IWR1 = iwr_for[1];
        __asm__ volatile("SSYNC; STI %0;" : : "d"(mask));
    }
    const uint32_t c0 = jim_op1_cycles();
    __asm__ volatile("SSYNC; IDLE;");
    idle_cycles += jim_op1_cycles() - c0;
    idles++;
    idle_woke[0] |= SIC_ISR0; /* reads only: which peripheral lines were up when it woke */
    idle_woke[1] |= SIC_ISR1;
}

/* The main loop, for ever. */
static void __attribute__((noinline, noreturn)) run(void)
{
    uint32_t last = jim_op1_cycles(), now_ms = 0, spare = 0;
    for (;;) {
        jim_op1_usb_service(); /* and the restart request (E34) */
        jim_hal_op1_screen_stream(); /* E188: the screen to a computer that asks for it */
#ifdef JIM_TEST_RESTART_MS
        if (now_ms >= JIM_TEST_RESTART_MS) { /* jimos-os-miditest: back to the installed image, whatever happens */
            jim_hal_log(JIM_LOG_WARN, "test", "restarting into the installed image, as planned");
            jim_op1_restart();
        }
#endif
        usb_pass(now_ms); /* M7: the keyboard's notes to the host as USB MIDI, and USB's counts */
        rejoin_check(now_ms); /* E361 */
#ifndef JIM_DIAG_NO_STORE
        { /* E380: between passes the controller is at rest (0x0011: not busy, its write buffer empty); said when not */
            static uint16_t was = 0x0011u;
            static uint8_t said;
            const uint16_t st = jim_nand_stat();
            if (st != was && said < 16u) {
                said++;
                was = st;
                nand_stat_line("between passes: the controller's status ");
            }
        }
        if (jim_op1_ramrun_pending()) { /* E380: what the next image will find */
            nand_stat_line(jim_fs_idle(jim_op1_store_fs()) ? "handing over, the storage idle: the controller's status "
                                                           : "handing over, the storage at work: the controller's status ");
        }
#endif
        jim_op1_ramrun_service(); /* and a run from RAM (E45) */
#ifndef JIM_TEST_NMI
        jim_op1_ramrun_feed();    /* the loader's watchdog, if it armed one */
#endif
        jim_op1_audio_service();  /* the next half of the audio ring (E48) */
        if (panel.script == 'S') {
            jim_op1_panel_video_service(); /* the Samsung panel's video streams on (E28) */
        }
        const uint32_t t = jim_op1_cycles();
        spare += t - last; /* 400,000 cycles a millisecond at 400 MHz */
        last = t;
        now_ms += spare / 400000u;
        spare %= 400000u;
        jim_hal_op1_set_time(now_ms);
        jim_crash_tick(now_ms);
        watch_interrupts();
#ifdef JIM_TEST_NAND
        if (now_ms >= 3000u) {
            nand_survey_step(); /* jimos-os-nandread (M6 stage 4): a step a pass, read only */
        }
#endif
#ifdef JIM_TEST_NAND_DMA
        if (now_ms >= 3000u) {
            nand_dma_test_step(); /* jimos-os-nanddma (E136): a page a pass, read only */
        }
#endif
#ifdef JIM_TEST_BURST
        { /* jimos-os-bursttest (E103): the worst a module could do to SDRAM, every pass of the main loop: 64 KB of
           * back-to-back stores, then the same read, changed and written back, in order (E101's FFT ran like this, in
           * open rows, at the bus's full speed; scattered accesses, each waiting for a row to open, didn't starve the
           * video at all in the first try). With E103's priority the panel's video must never underrun (ppi in the
           * 10 s line stays 0x0800). Never installed. */
            static uint32_t burst[1u << 14] __attribute__((section(".sdram"), aligned(32)));
            static uint32_t next_s = 10000u;
            volatile uint32_t *const w = burst;
            const int on = now_ms >= 10000u && now_ms < 30000u; /* 20 s of it, then quiet: USB and the log come back */
            if (now_ms >= next_s && now_ms < 32000u) { /* every second: the loop alive, the bus setting, the video */
                next_s += 1000u;
                char bl[60], bn[12];
                jim_str_copy(bl, sizeof bl, on ? "burst on: passes " : "burst off: passes ");
                jim_decimal(bn, (int32_t)burst_passes);
                jim_str_append(bl, sizeof bl, bn);
                jim_str_append(bl, sizeof bl, " amgctl ");
                jim_hex(bn, jim_op1_sdram_amgctl(), 4);
                jim_str_append(bl, sizeof bl, bn);
                jim_str_append(bl, sizeof bl, " ppi ");
                jim_hex(bn, jim_op1_display_status(), 8);
                jim_str_append(bl, sizeof bl, bn);
                jim_hal_log(JIM_LOG_INFO, "test", bl);
                burst_passes = 0;
            }
            for (uint32_t i = 0; on && i < (1u << 14); i += 4) {
                w[i] = i;
                w[i + 1] = i;
                w[i + 2] = i;
                w[i + 3] = i;
            }
            for (uint32_t i = 0; on && i < (1u << 14); i += 2) {
                const uint32_t x = w[i], y = w[i + 1];
                w[i] = y + 1u;
                w[i + 1] = x + 1u;
            }
            burst_passes++;
        }
#endif
        static uint32_t heard, heard_at;
        const uint32_t rendered = jim_op1_audio_rendered();
        if (rendered != heard || !codec_clocked) {
            heard = rendered;
            heard_at = now_ms;
        } else if (now_ms - heard_at >= 2000u) {
            jim_crash_now(JIM_CRASH_AUDIO); /* E69: the audio interrupt stopped: record it and restart */
        }
#ifdef JIM_TEST_ISOLATE
        jim_op1_isolate_test_main(now_ms); /* E220 */
#endif
#if JIM_TEST_CRASH == 2
        static int stopped; /* once, at 5 s (E128: `heard_at < 5000` needed a pass with no new block after 5 s, which a
                             * busier main loop never had) */
        if (now_ms >= 5000u && !stopped) { /* jimos-os-stalltest (E69): the audio interrupt masked */
            stopped = 1;
            jim_hal_log(JIM_LOG_WARN, "test", "stopping the audio interrupt on purpose");
            uint32_t mask;
            __asm__ volatile("CLI %0;" : "=d"(mask));
            mask &= ~(1u << 11);
            __asm__ volatile("STI %0;" : : "d"(mask));
        }
#elif defined JIM_TEST_CRASH
        if (now_ms >= 5000u) { /* jimos-os-crashtest (E69): a misaligned 32-bit read, an exception */
            jim_hal_log(JIM_LOG_WARN, "test", "crashing on purpose: a misaligned 32-bit read");
            static uint32_t words[2];
            uint32_t got;
            /* In assembly: from C, GCC splits a read it knows is misaligned into aligned halves (the first try). */
            __asm__ volatile("%0 = [%1];" : "=d"(got) : "a"((uint32_t)words + 2u) : "memory");
            (void)got;
        }
#endif
        jim_os_pass_begin(); /* E146: a long pass logged by stage */
        uint32_t c0 = jim_op1_cycles();
        jim_keys_poll(now_ms, jim_os_input);
        uint32_t c1 = jim_op1_cycles();
        worst_keys = c1 - c0 > worst_keys ? c1 - c0 : worst_keys;
        static int switch_was = 1;
#if defined(JIM_TEST_STANDBY)
        /* jimos-os-standbytest: the switch read off from 10 s, as if switched off with USB in; the main loop says it is
         * alive every second (a hang in standby: the watchdog restarts the unit into the installed image). */
        const int power_switch = now_ms >= 10000u ? 0 : jim_keys_power_switch();
        {
            static uint32_t said;
            if (now_ms >= 10000u && now_ms - said >= 1000u) {
                said = now_ms;
                char sl[40], sn[12];
                jim_str_copy(sl, sizeof sl, "standby alive, ms ");
                jim_decimal(sn, (int32_t)now_ms);
                jim_str_append(sl, sizeof sl, sn);
                jim_hal_log(JIM_LOG_INFO, "test", sl);
            }
        }
#else
        const int power_switch = jim_keys_power_switch();
#endif
        if (power_switch >= 0 && power_switch != switch_was) { /* E74: off with USB in: standby */
            switch_was = power_switch;
            if (!power_switch) {
                jim_crash_power_off(now_ms); /* E155: on battery the power goes within moments: not a hang */
            }
            jim_os_power(power_switch, now_ms);
            if (power_switch) {
                /* E76: on again: restart, as the stock application does; TE-BOOT powers the panel up again */
                jim_hal_log(JIM_LOG_INFO, "os", "power switch on: restarting");
                jim_op1_restart();
            }
        }
        if (!jim_os_standby()) {
            jim_leds_vu(now_ms, jim_op1_audio_heard()); /* E85: the LED strip as a VU meter */
        } else {
            jim_leds_off();
        }
        if (jim_os_standby()) {
            jim_hal_op1_panel_off(); /* E76, E83: any standby, the panel's supply off (SAFETY.md S8); once */
            if (jim_gauge_low() && jim_gauge_charging() == 1) { /* E83: charging again after a low battery */
                jim_hal_log(JIM_LOG_INFO, "battery", "charging: restarting");
                jim_op1_restart();
            }
        }
        jim_os_pass_mark("keys");
        c0 = jim_op1_cycles();
        if (codec_clocked) {
            jim_volume_poll(now_ms); /* the volume knob (E65) */
        }
        jim_gauge_poll(now_ms); /* the battery gauge (E66) */
        jim_op1_radio_poll(now_ms); /* E213: the FM receiver's service: nothing while it is off */
        jim_accel_poll(now_ms); /* the accelerometer (E79) */
        jim_rtc_poll(now_ms);   /* the real-time clock: logged (E82), a set carried on (E278) */
        c1 = jim_op1_cycles();
        worst_sensors = c1 - c0 > worst_sensors ? c1 - c0 : worst_sensors;
        sum_sensors += (c1 - c0) >> 8;
        passes++;
        while (injected_tail != injected_head) { /* E61: events sent over USB, as real ones */
            const jim_input *event = &injected[injected_tail & 31u];
            if (event->kind == JIM_INPUT_TURN) {
                jim_keys_note_turn(event->id, event->delta); /* E190: logged as the encoders' own turns */
            }
            jim_os_input(event, now_ms);
            injected_tail = injected_tail + 1u;
        }
        jim_os_pass_mark("sensors");
        c0 = jim_op1_cycles();
        module_service(); /* ADR 0018: a module file pushed over USB, loaded before the pass */
        clock_service();  /* E278: a time for the clock sent over USB (`jimos clock set`) */
        const uint32_t tick0 = jim_op1_cycles();
        jim_os_tick(now_ms);
        /* E394 (the audit's 9): a pass whose tick was long (a frame drawn: 15 to 20 ms) leaves the storage's step to
         * the next pass, which comes at once: the step is 3 ms of NAND while recording and 8 ms when the collector
         * moves a block (E378), and it made the longest pass 34 ms. Never two passes running, so a screen that
         * draws in every pass still has its storage. */
        static int store_waited;
        const int store_waits = !store_waited && jim_op1_cycles() - tick0 > 8u * JIM_OP1_CYCLES_PER_MS;
        store_waited = store_waits;
#if defined(JIM_DIAG_LOAD)
        diag_load_step();
#endif
#if defined(JIM_DIAG_SYNTHS)
        diag_synths_step(now_ms);
#endif
#ifdef JIM_NAND_UNMARK_SET
        unmark_step(now_ms);
#endif
#if defined(JIM_DIAG_NO_STORE)
        (void)store_service; /* jimos-os-nostore: never started, never stepped */
#else
        if (!store_waits) {
            store_service(now_ms); /* ADR 0011: the storage's step */
        }
        jim_op1_disk_service(now_ms); /* disk mode: the computer served, or its changes saved */
#endif
        (void)store_waits;
#ifdef JIM_TEST_TAPESTORE
        jim_op1_tapestore_test(now_ms, (uint8_t *)jim_op1_bulk); /* jimos-os-tapetest (E301) */
#endif
        jim_os_pass_mark("store");
        jim_os_pass_end();
        c1 = jim_op1_cycles();
        worst_tick = c1 - c0 > worst_tick ? c1 - c0 : worst_tick;
        static uint32_t next_report = 10000;
        if (now_ms >= next_report) {
            report(now_ms, &next_report);
        }
        idle_pass(now_ms);
    }
}

int main(void)
{
    const int failed = start();
    if (failed) {
        return failed;
    }
    run();
}
