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
#include "store_ram.h"
#include "store_usb.h"
#include "leds.h"
#include "rtc.h"
#include "crash.h"
#include "hal_op1.h"
#include "keys.h"
#include "volume.h"
#include "gauge.h"
#include "jim/os.h"
#include "jim/engines/arp.h"
#include "jim/engines/delay.h"
#include "jim/engines/drive.h"
#include "jim/engines/drumsampler.h"
#include "jim/engines/drumsynth.h"
#include "jim/engines/endless.h"
#include "jim/engines/eq.h"
#include "jim/engines/lfo.h"
#include "jim/engines/library.h"
#include "jim/engines/metronome.h"
#include "jim/engines/mixer.h"
#include "jim/engines/recorder.h"
#include "jim/engines/reverb.h"
#include "jim/engines/sampler.h"
#include "jim/engines/sine.h"
#include "jim/engines/sub.h"
#include "jim/engines/tape.h"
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

/* In .persist (op1.ld, E45): the same address in every image, so the panel keeps streaming it across a RAM run. */
static jim_rgb565 frame[JIM_OP1_DISPLAY_MAX_PIXELS] __attribute__((section(".persist.1frame"), aligned(32)));

#define SCREEN_REQUEST 7u

#ifdef JIM_TEST_NAND
#include "nand_read.h"
/* jimos-os-nandread (M7 storage stage 2, docs/plans/m7-full-hardware.md): the stock storage area read over USB, read
 * only (SAFETY.md S3's read-only NAND code). Vendor request 13, `at` = (block * 64 + page) << 12 | column: up to 64
 * bytes of that page from that column (0-2111, the spare at 2048). Only blocks 132-4095 (the YAFFS2), never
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

static int vendor_in(uint8_t request, uint16_t value, uint16_t index, uint8_t *out, unsigned max)
{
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
    if (request == JIM_STORE_USB_READ) {
        return jim_op1_store_usb_in((uint32_t)value | (uint32_t)index << 16, out, max); /* jimos backup (M6) */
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
        return store; /* jimos restore (M6) */
    }
    if (request != INPUT_REQUEST) {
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

/* The instrument's state, in L1 data bank B (E48): render reads it every sample. */
static uint64_t synth_state[2048 / 8] __attribute__((section(".l1b"), aligned(8)));

/* E72: the power switch hunt (M3.12). The system interrupt controller's raw status (SIC_ISR0, SIC_ISR1: a
 * peripheral's interrupt line, masked or not; reads only): each bit that starts to move is logged once, with the
 * time. The busy ones (audio DMA, USB, I2C) show up in the first seconds; a later one came from something else. */
#define SIC_ISR0 (*(volatile uint32_t *)0xFFC00120u)
#define SIC_ISR1 (*(volatile uint32_t *)0xFFC00160u)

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

#ifdef JIM_TEST_NAND_FIRST
#include "bch.h"
#include "nand_read.h"
#include "nand_write.h"
/* jimos-os-nandfirst (M6 stage 5, E115; the owner awake and approving, 2026-12-03): the first write on a unit's NAND.
 * TE-BOOT's blocks 0-3 hashed (data and spare); block 80's marks checked; block 80 erased, its page 0 programmed with
 * a pattern and BCH parity, read back and checked; block 80 erased again (left as it was); blocks 0-3 hashed again.
 * Every step logged. */
static uint8_t first_page[JIM_NAND_PAGE + JIM_NAND_SPARE] __attribute__((section(".sdram")));

static uint32_t boot_blocks_hash(void)
{
    uint32_t h = 0x811C9DC5u;
    for (uint32_t b = 0; b < 4u; b++) {
        for (uint32_t p = 0; p < JIM_NAND_PAGES; p++) {
            if (jim_nand_read(b, p, 0, first_page, JIM_NAND_PAGE + JIM_NAND_SPARE)) {
                return 0;
            }
            for (uint32_t i = 0; i < JIM_NAND_PAGE + JIM_NAND_SPARE; i++) {
                h = (h ^ first_page[i]) * 0x01000193u;
            }
        }
    }
    return h;
}

static void first_log(const char *a, uint32_t v)
{
    char line[72], n[12];
    jim_str_copy(line, sizeof line, a);
    jim_hex(n, v, 8);
    jim_str_append(line, sizeof line, n);
    jim_hal_log(JIM_LOG_INFO, "test", line);
}

static void nand_first_write(void)
{
    jim_bch_init();
    first_log("nand first: reset ", (uint32_t)jim_nand_reset());
    const uint32_t before = boot_blocks_hash();
    first_log("nand first: blocks 0-3 hash before ", before);
    uint8_t s0[JIM_NAND_SPARE], s1[JIM_NAND_SPARE];
    const int r = jim_nand_read(80, 0, JIM_NAND_PAGE, s0, sizeof s0) | jim_nand_read(80, 1, JIM_NAND_PAGE, s1, sizeof s1);
    first_log("nand first: block 80 marks (s0[0] s0[63] s1[63]) ",
              (uint32_t)r << 24 | (uint32_t)s0[0] << 16 | (uint32_t)s0[63] << 8 | s1[63]);
    first_log("nand first: erase 80 ", (uint32_t)jim_nand_erase(80));
    static uint8_t data[JIM_NAND_PAGE] __attribute__((section(".sdram")));
    uint8_t spare[JIM_NAND_SPARE];
    for (uint32_t i = 0; i < JIM_NAND_PAGE; i++) {
        data[i] = (uint8_t)(i * 7u + (i >> 8) + 0x5Au);
    }
    for (uint32_t i = 0; i < JIM_NAND_SPARE; i++) {
        spare[i] = 0xFF;
    }
    for (uint32_t k = 0; k < 4u; k++) {
        jim_bch_encode(&data[k * JIM_BCH_DATA], &spare[8u + 8u * k]);
    }
    first_log("nand first: program 80/0 ", (uint32_t)jim_nand_program(80, 0, data, spare));
    const int rd = jim_nand_read(80, 0, 0, first_page, JIM_NAND_PAGE + JIM_NAND_SPARE);
    uint32_t raw_diff = 0;
    for (uint32_t i = 0; i < JIM_NAND_PAGE; i++) {
        raw_diff += first_page[i] != data[i];
    }
    int corrected = 0;
    for (uint32_t k = 0; k < 4u; k++) {
        const int c = jim_bch_correct(&first_page[k * JIM_BCH_DATA], &first_page[JIM_NAND_PAGE + 8u + 8u * k]);
        corrected = c < 0 || corrected < 0 ? -1 : corrected + c;
    }
    first_log("nand first: read back ", (uint32_t)rd);
    first_log("nand first: bytes differing before ECC ", raw_diff);
    first_log("nand first: bits corrected (-1: too many) ", (uint32_t)corrected);
    first_log("nand first: erase 80 again ", (uint32_t)jim_nand_erase(80));
    int clean = !jim_nand_read(80, 0, 0, first_page, JIM_NAND_PAGE + JIM_NAND_SPARE);
    for (uint32_t i = 0; i < JIM_NAND_PAGE + JIM_NAND_SPARE && clean; i++) {
        clean = first_page[i] == 0xFFu;
    }
    first_log("nand first: block 80 erased after ", (uint32_t)clean);
    const uint32_t after = boot_blocks_hash();
    first_log("nand first: blocks 0-3 hash after ", after);
    first_log("nand first: blocks 0-3 unchanged ", (uint32_t)(before == after && before != 0));
}
#endif
#ifdef JIM_NAND_STORE
#include "bch.h"
#include "nand_read.h"
#include "nand_store.h"
#endif
#ifdef JIM_YAFFS_STORE
#include "nand_write.h"
#include "yaffs_store.h"
/* M7 (docs/plans/m7-full-hardware.md): the store kept in the stock storage area, /jimos/store, through the guarded
 * driver (SAFETY.md S3); region A only if that can't mount. 1.5 MB of .slow for the filesystem's index: JimOS's files'
 * chunks only (E129; TE's took 4 MB, from the recorder's memory). */
static uint8_t yaffs_index[1536u << 10] __attribute__((section(".slow"), aligned(32))); /* E129: 4 MB before */

static int store_page(void *ctx, uint32_t block, uint32_t page, uint32_t column, uint8_t *out, uint32_t n)
{
    (void)ctx;
    return jim_nand_read(block, page, column, out, n);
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
#endif
#ifdef JIM_TEST_NAND
#include "nand_read.h"
#include "yaffs_read.h"
/* jimos-os-nandread (M6 stage 4, docs/plans/m6-storage.md): the NAND read and logged, nothing written (the driver
 * can't: SAFETY.md S3's read-only NAND code). The ID and status; the controller's timing as TE-BOOT left it; block 4's first page and
 * a checksum (FNV-1a) of its first 16 pages, to compare with the installed image; then each block of the application
 * area, 4-131: erased (page 0 all 0xFF, data and spare), holding data, or marked bad (page 0's spare byte 0, or byte
 * 63 of page 0 or 1, not 0xFF: Micron's mark and the boot ROM's). A step a main-loop pass. */
static void nand_log(const char *a, uint32_t v, int digits)
{
    char line[72], n[12];
    jim_str_copy(line, sizeof line, a);
    jim_hex(n, v, digits);
    jim_str_append(line, sizeof line, n);
    jim_hal_log(JIM_LOG_INFO, "test", line);
}

/* M7 storage stage 3 (docs/plans/m7-full-hardware.md): the stock storage area's YAFFS2 mounted by JimOS's reader
 * (yaffs_read.c), read only; what it found and how long it took, the root's entries, and /OP1_vdk.ldr's size and
 * FNV-1a (TE-BOOT's copy of the installed image: compare with the package's). Blocks the main loop while it runs
 * (a test image). */
static uint8_t yaffs_memory[8u << 20] __attribute__((section(".slow"), aligned(32)));

static int yaffs_page(void *ctx, uint32_t block, uint32_t page, uint32_t column, uint8_t *out, uint32_t n)
{
    (void)ctx;
    return jim_nand_read(block, page, column, out, n);
}

static void yaffs_line(const char *a, uint32_t v, const char *b, uint32_t w)
{
    char line[96], n[12];
    jim_str_copy(line, sizeof line, a);
    jim_decimal(n, (int32_t)v);
    jim_str_append(line, sizeof line, n);
    jim_str_append(line, sizeof line, b);
    jim_decimal(n, (int32_t)w);
    jim_str_append(line, sizeof line, n);
    jim_hal_log(JIM_LOG_INFO, "test", line);
}

#ifdef JIM_TEST_YAFFS_WRITE
#include "nand_write.h"
#include "yaffs_write.h"
/* jimos-os-yaffsfirst (M7 storage stage 5, docs/plans/m7-full-hardware.md; SAFETY.md S3, the owner's approval): the
 * unit's first write into the stock storage area, once mounted. No /jimos/test.txt: /jimos made if needed and the
 * file written (3,000 bytes, two chunks), read back. There: its bytes checked, then removed. Only under /jimos. */
static int yaffs_flash_erase(void *ctx, uint32_t block)
{
    (void)ctx;
    return jim_nand_erase(block);
}

static int yaffs_flash_program(void *ctx, uint32_t block, uint32_t page, const uint8_t *data, const uint8_t *spare)
{
    (void)ctx;
    return jim_nand_program(block, page, data, spare);
}

static void yaffs_first_write(jim_yaffs *fs)
{
    static uint8_t want[3000] __attribute__((section(".sdram")));
    static uint8_t back[3000] __attribute__((section(".sdram")));
    static jim_yaffs_writer w __attribute__((section(".sdram")));
    for (uint32_t i = 0; i < sizeof want; i++) {
        want[i] = i < 15u ? (uint8_t)"JimOS was here."[i] : (uint8_t)('a' + (i * 7u) % 26u);
    }
    jim_yaffs_writer_init(&w, fs, (jim_yaffs_flash){ yaffs_flash_erase, yaffs_flash_program, 0 });
    const uint32_t existing = jim_yaffs_lookup(fs, "/jimos/test.txt");
    if (existing) {
        const int32_t n = jim_yaffs_read(fs, existing, 0, back, sizeof back);
        int same = n == (int32_t)sizeof want;
        for (uint32_t i = 0; i < sizeof want && same; i++) {
            same = back[i] == want[i];
        }
        yaffs_line("yaffs write: /jimos/test.txt found, bytes ", (uint32_t)n, " same ", (uint32_t)same);
        const int removed = jim_yaffs_remove(&w, "/jimos/test.txt");
        yaffs_line("yaffs write: removed (0 ok) ", (uint32_t)-removed, " in block ", w.block);
        yaffs_line("yaffs write: lookup after ", jim_yaffs_lookup(fs, "/jimos/test.txt"), " ", 0);
        return;
    }
    uint32_t dir = jim_yaffs_lookup(fs, "/jimos");
    if (!dir) {
        dir = jim_yaffs_mkdir(&w, "/", "jimos");
        yaffs_line("yaffs write: mkdir /jimos id ", dir, " in block ", w.block);
    }
    const uint32_t id = dir ? jim_yaffs_create(&w, "/jimos", "test.txt", want, sizeof want) : 0;
    yaffs_line("yaffs write: created /jimos/test.txt id ", id, " block ", w.block);
    yaffs_line("yaffs write: sequence ", w.sequence, " pages ", w.page);
    const int32_t n = id ? jim_yaffs_read(fs, id, 0, back, sizeof back) : -1;
    int same = n == (int32_t)sizeof want;
    for (uint32_t i = 0; i < sizeof want && same; i++) {
        same = back[i] == want[i];
    }
    yaffs_line("yaffs write: read back bytes ", (uint32_t)n, " same ", (uint32_t)same);
    yaffs_line("yaffs write: free blocks ", fs->blocks_free, " checkpoint ", fs->blocks_checkpoint);
}
#endif

/* A step a main-loop pass (the audio is serviced there: E116's stall net restarts the unit after 2 s). 1 while
 * there's more. */
static int yaffs_survey(void)
{
    static jim_yaffs fs __attribute__((section(".sdram")));
    static uint8_t chunk[2048] __attribute__((section(".sdram")));
    static int stage;
    static uint32_t start, ldr, h, total, cycles;
    if (stage == 0) {
        start = jim_op1_cycles();
        cycles = 0;
        stage = jim_yaffs_begin(&fs, yaffs_page, 0, yaffs_memory, sizeof yaffs_memory) ? 3 : 1;
        if (stage == 3) {
            jim_hal_log(JIM_LOG_WARN, "test", "yaffs: too little memory");
        }
        return stage != 3;
    }
    if (stage == 1) {
        const uint32_t t = jim_op1_cycles();
        const int r = jim_yaffs_step(&fs);
        cycles += jim_op1_cycles() - t;
        if (r > 0) {
            return 1;
        }
        yaffs_line("yaffs: mount ", (uint32_t)-r, " busy ms ", cycles / (jim_hal_cycles_hz() / 1000u));
        yaffs_line("yaffs: mount took ms ", (jim_op1_cycles() - start) / (jim_hal_cycles_hz() / 1000u), " ", 0);
        if (r) {
            stage = 3;
            return 0;
        }
        yaffs_line("yaffs: blocks used ", fs.blocks_used, " free ", fs.blocks_free);
        yaffs_line("yaffs: blocks retired ", fs.blocks_retired, " checkpoint ", fs.blocks_checkpoint);
        yaffs_line("yaffs: summaries ", fs.summaries, " objects ", fs.object_count);
        yaffs_line("yaffs: data chunks ", fs.chunks, " ecc fixed ", fs.ecc_fixed);
        yaffs_line("yaffs: ecc failed ", fs.ecc_failed, " summary gaps ", fs.summary_gaps);
        for (uint32_t i = 0;; i++) {
            const uint32_t id = jim_yaffs_entry(&fs, JIM_YAFFS_ROOT, i);
            const jim_yaffs_object *o = id ? jim_yaffs_object_of(&fs, id) : 0;
            if (!o) {
                break;
            }
            char line[96], n[12];
            jim_str_copy(line, sizeof line, "yaffs: /");
            jim_str_append(line, sizeof line, jim_yaffs_name(&fs, o));
            jim_str_append(line, sizeof line, o->type == JIM_YAFFS_DIR ? "/ id " : " id ");
            jim_decimal(n, (int32_t)o->id);
            jim_str_append(line, sizeof line, n);
            jim_str_append(line, sizeof line, " size ");
            jim_decimal(n, (int32_t)o->size);
            jim_str_append(line, sizeof line, n);
            jim_str_append(line, sizeof line, " at ");
            jim_decimal(n, (int32_t)(o->header >> 6));
            jim_str_append(line, sizeof line, n);
            jim_str_append(line, sizeof line, ":");
            jim_decimal(n, (int32_t)(o->header & 63u));
            jim_str_append(line, sizeof line, n);
            jim_hal_log(JIM_LOG_INFO, "test", line);
        }
#ifdef JIM_TEST_YAFFS_WRITE
        yaffs_first_write(&fs);
#endif
        ldr = jim_yaffs_lookup(&fs, "/OP1_vdk.ldr");
        h = 0x811C9DC5u;
        total = 0;
        start = jim_op1_cycles();
        stage = 2;
        return 1;
    }
    if (stage == 2) { /* /OP1_vdk.ldr, a page a pass */
        const int32_t n = jim_yaffs_read(&fs, ldr, total, chunk, sizeof chunk);
        for (int32_t i = 0; i < n; i++) {
            h = (h ^ chunk[i]) * 0x01000193u;
        }
        if (n > 0) {
            total += (uint32_t)n;
            return 1;
        }
        if (n < 0) {
            yaffs_line("yaffs: read failed at ", total, " id ", ldr);
        }
        yaffs_line("yaffs: /OP1_vdk.ldr bytes ", total, " in ms ",
                   (jim_op1_cycles() - start) / (jim_hal_cycles_hz() / 1000u));
        nand_log("yaffs: /OP1_vdk.ldr fnv1a ", h, 8);
        stage = 3;
    }
    return 0;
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
    if (step == 1000 && !yaffs_survey()) { /* M7 storage stage 3: the stock storage area's YAFFS2, read */
        step = 1001; /* done */
    }
}
#endif

int main(void)
{
    /* E95: the instruction cache first, for the code in SDRAM (op1.ld's .text_sdram, main among it). It is off at
     * every reset, and turned off before every restart and hand-over (restart.c, ramrun.c). */
    const uint32_t imem_at_start = jim_op1_cache_imem();
    jim_op1_watchdog_nmi(); /* first: a hang's reset must find the cache off (op1_restart.h) */
    jim_op1_cache_on();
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
    static jim_op1_panel_result panel;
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
    jim_hal_op1_init(frame, screen);
    { /* the slot graph (ADR 0008, E99): memory for effects added at run time, and the effects the browser offers */
        static uint64_t fast[4096 / 8] __attribute__((section(".l1a_hi"), aligned(32)));
        /* ADR 0009: the SDRAM above the RAM-run loader, to 64 MB (op1.ld's .slow): samples, the recorder, delay
         * lines; it was 2 MB in .sdram */
#ifdef JIM_TEST_NAND
        static uint8_t slow[0x013F0000u - (6u << 20) - (8u << 20)] __attribute__((section(".slow"), aligned(32)));
#elif defined(JIM_YAFFS_STORE)
        static uint8_t slow[0x013F0000u - (6u << 20) - (1536u << 10)] __attribute__((section(".slow"), aligned(32)));
#else
        static uint8_t slow[0x013F0000u - (6u << 20)] __attribute__((section(".slow"), aligned(32)));
#endif
        jim_os_memory(fast, sizeof fast, slow, sizeof slow);
        /* ADR 0009: storage, in SDRAM until NAND's review (gone at restart): the last 6 MB of .slow */
        static uint8_t files[6u << 20] __attribute__((section(".slow"), aligned(32)));
        jim_op1_store_init(files, sizeof files);
#ifdef JIM_NAND_STORE
        { /* M6 (docs/plans/m6-storage.md): the newest snapshot from the NAND. No image defines JIM_NAND_STORE until the
           * owner approves the unit's first write (SAFETY.md S3: the write driver is linked into emulator images only) */
            jim_bch_init();
            const int reset = jim_nand_reset();
            const int loaded = reset ? -1 : jim_op1_nand_store_load();
            jim_hal_log(loaded < 0 ? JIM_LOG_WARN : JIM_LOG_INFO, "store",
                        loaded == 0 ? "loaded from the NAND" : loaded == 1 ? "nothing on the NAND yet" : "NAND unreadable");
        }
#endif
#ifdef JIM_YAFFS_STORE
        if (jim_op1_yaffs_store_begin(store_page, (jim_yaffs_flash){ store_erase, store_program, 0 }, yaffs_index,
                                      sizeof yaffs_index, jim_op1_nand_store_retire_step)) {
            jim_hal_log(JIM_LOG_WARN, "store", "stock area: too little memory; region A only");
        }
#endif
        uint32_t scratch_bytes;
        void *scratch = jim_hal_op1_idle_scratch(&scratch_bytes);
        jim_os_idle_scratch(scratch, scratch_bytes); /* E101: idle()'s FFTs in L1, not SDRAM */
        static uint64_t audio_scratch[1024 / 8]; /* ADR 0009: process()'s shared scratch (the reverb's bursts), L1 */
        jim_os_audio_scratch(audio_scratch, sizeof audio_scratch);
        jim_os_catalogue_add(&jim_engine_drive);
        jim_os_catalogue_add(&jim_engine_eq);
        jim_os_catalogue_add(&jim_engine_delay); /* M5 (ADR 0009): the effects, the sequencers, the library */
        jim_os_catalogue_add(&jim_engine_reverb);
        jim_os_catalogue_add(&jim_engine_endless);
        jim_os_catalogue_add(&jim_engine_arp);
        jim_os_catalogue_add(&jim_engine_library);
        jim_os_catalogue_add(&jim_engine_lfo);
        jim_os_catalogue_add(&jim_engine_tape); /* shift + tape: the multitracks */
        jim_os_catalogue_add(&jim_engine_recorder); /* shift + COM: the recorders */
        /* ADR 0009: the synth's L1 joins the fast arena; the core places sources there at run time (the browser) */
        jim_os_memory_fast_more(synth_state, sizeof synth_state);
        jim_os_instrument_add(JIM_UNIT_SYNTH, &jim_engine_sub);
        jim_os_instrument_add(JIM_UNIT_SYNTH, &jim_engine_sine);
        jim_os_instrument_add(JIM_UNIT_SYNTH, &jim_engine_sampler);
        jim_os_instrument_add(JIM_UNIT_DRUM, &jim_engine_drumsynth);
        jim_os_instrument_add(JIM_UNIT_DRUM, &jim_engine_drumsampler);
    }
    /* the tape's tracks first (the mixer's, from L1 while there is room), then the sources: the synth's sub, the drum */
    { /* the tape slot (tape.md): its state, and the big memory cleared by memory DMA */
        static uint64_t tape_state[JIM_TAPE_STATE_BYTES / 8u]; /* in L1 (E88 made room) */
        const int cleared = jim_op1_bulk_zero();
        jim_os_set_module(JIM_SLOT_TAPE, &jim_engine_tape, tape_state, sizeof tape_state, cleared == 0 ? jim_op1_bulk : 0,
                          cleared == 0 ? JIM_OP1_BULK_BYTES : 0u);
    }
    jim_os_put(JIM_UNIT_MIXER, 0, &jim_engine_mixer); /* ADR 0009: the mixer key's T1 */
    jim_os_set_source(JIM_UNIT_SYNTH, &jim_engine_sub, 0, 0, 0, 0, 0); /* the keyboard plays it (E48) */
    jim_os_set_source(JIM_UNIT_DRUM, &jim_engine_drumsynth, 0, 0, 0, 0, 0); /* E98: drum mode's */
    jim_os_put(JIM_UNIT_CLOCK, 0, &jim_engine_metronome); /* the tempo key */
    jim_os_put(JIM_UNIT_RECORDER, 0, &jim_engine_recorder); /* COM: album, last: it takes what slow memory is left */
    /* The safe area (jim/ui.h): on the Samsung panel, measured with the safe-area finder on the test unit (E42):
     * columns 0-316 and rows 0-146 visible; the bezel hides columns 317-319 and rows 147-159. Other panels: all
     * of it, until measured. */
    const jim_rect safe = { 0, 0, panel.script == 'S' ? 317 : screen.width, panel.script == 'S' ? 147 : screen.height };
    jim_os_start(screen.width, screen.height, safe, 0);
    {
        char line[32], n[8];
        jim_str_copy(line, sizeof line, "SWRST at start ");
        jim_hex(n, jim_crash_swrst(), 4);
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
    jim_op1_usb_set_string(JIM_OP1_USB_PRODUCT, "JimOS " JIM_OS_VERSION);
    measure_codec(panel.script); /* the codec set up and its clock checked (50 ms), outputs off until it clocks (E62) */
    if (codec_clocked) {
        /* E57, E59b: the codec clocks: its outputs on (headphones at -24 dB, R6 all on), the speaker amplifier as
         * the stock firmware enables it (E52: register 1 0x23, then 0x43), and only then the audio's transmit side,
         * as the stock firmware orders it. */
        log_number("outputs on: ", (uint32_t)jim_op1_codec_outputs_on(), 0);
        log_number("amplifier 0x23: ", (uint32_t)jim_op1_twi_write(0x58, 0x01, 0x23), 0);
        log_number("amplifier 0x43: ", (uint32_t)jim_op1_twi_write(0x58, 0x01, 0x43), 0);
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
    }
    jim_op1_usb_on_vendor_in(vendor_in); /* the log: jimos log (E37) */
    jim_op1_usb_on_vendor_out(vendor_out); /* images to run from RAM (jimos run, E45), input events (jimos do, E61) */
    jim_op1_ramrun_set_script(panel.script);
    jim_op1_usb_midi(jim_os_midi); /* M7: USB MIDI, the host's notes to the OS */
    jim_op1_usb_start();
    jim_hal_log(JIM_LOG_INFO, "usb", "started: JimOS 1209:0001");
    jim_keys_init(); /* the keys and encoders (E39) */
    jim_accel_start(); /* the accelerometer, set up as the stock firmware does (E79) */
    if (!warm) {
        jim_op1_watchdog_start(); /* E69: a hang restarts the unit (a RAM run has the loader's already) */
    }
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
    uint32_t last = jim_op1_cycles(), now_ms = 0, spare = 0;
    for (;;) {
        jim_op1_usb_service(); /* and the restart request (E34) */
#ifdef JIM_TEST_RESTART_MS
        if (now_ms >= JIM_TEST_RESTART_MS) { /* jimos-os-miditest: back to the installed image, whatever happens */
            jim_hal_log(JIM_LOG_WARN, "test", "restarting into the installed image, as planned");
            jim_op1_restart();
        }
#endif
        { /* M7: the keyboard's notes to the host, as USB MIDI */
            uint8_t m[3];
            static uint32_t queued, dropped;
            while (jim_os_midi_out(m)) {
                if (jim_op1_usb_midi_send(m)) {
                    dropped++; /* no host configured, or not reading */
                } else {
                    queued++;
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
#ifdef JIM_TEST_NAND_FIRST
        {
            static int done;
            if (now_ms >= 3000u && !done) {
                done = 1;
                nand_first_write(); /* once, 3 s in (M6 stage 5) */
            }
        }
#endif
#ifdef JIM_TEST_NAND
        if (now_ms >= 3000u) {
            nand_survey_step(); /* jimos-os-nandread (M6 stage 4): a step a pass, read only */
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
        static uint32_t worst_keys, worst_sensors, worst_tick; /* E92: what holds up the main loop, worst a 10 s */
        uint32_t c0 = jim_op1_cycles();
        jim_keys_poll(now_ms, jim_os_input);
        uint32_t c1 = jim_op1_cycles();
        worst_keys = c1 - c0 > worst_keys ? c1 - c0 : worst_keys;
        static int switch_was = 1;
        const int power_switch = jim_keys_power_switch();
        if (power_switch >= 0 && power_switch != switch_was) { /* E74: off with USB in: standby */
            switch_was = power_switch;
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
        c0 = jim_op1_cycles();
        if (codec_clocked) {
            jim_volume_poll(now_ms); /* the volume knob (E65) */
        }
        jim_gauge_poll(now_ms); /* the battery gauge (E66) */
        jim_accel_poll(now_ms); /* the accelerometer (E79) */
        jim_rtc_poll(now_ms);   /* the real-time clock, read (E82) */
        c1 = jim_op1_cycles();
        worst_sensors = c1 - c0 > worst_sensors ? c1 - c0 : worst_sensors;
        while (injected_tail != injected_head) { /* E61: events sent over USB, as real ones */
            jim_os_input(&injected[injected_tail & 31u], now_ms);
            injected_tail = injected_tail + 1u;
        }
        c0 = jim_op1_cycles();
        jim_os_tick(now_ms);
#ifdef JIM_NAND_STORE
        { /* M6: a snapshot once the store has changed and gone quiet, a step a pass */
            static uint32_t logged;
            static int started;
            if (!started) { /* the snapshot loaded at start isn't a save */
                started = 1;
                logged = jim_op1_nand_store_sequence();
            }
#ifdef JIM_YAFFS_STORE
            static int state = -1;
            static uint32_t saves;
            jim_op1_yaffs_store_tick(now_ms);
            if (jim_op1_yaffs_store_state() != state) { /* the stock area's store: what happened, once */
                state = jim_op1_yaffs_store_state();
                const jim_yaffs *fs = jim_op1_yaffs_store_fs();
                char line[64], n[12];
                static int mounted_logged;
                if (state == JIM_YAFFS_STORE_READY && !mounted_logged) {
                    mounted_logged = 1; /* once, when ready: a fast mount may turn into a full one while loading */
                    jim_str_copy(line, sizeof line, jim_op1_yaffs_store_full() ? "stock area mounted (all), ready at ms "
                                                                              : "stock area mounted (fast), ready at ms ");
                    jim_decimal(n, (int32_t)now_ms);
                    jim_str_append(line, sizeof line, n);
                    jim_str_append(line, sizeof line, ", free blocks ");
                    jim_decimal(n, (int32_t)fs->blocks_free);
                    jim_str_append(line, sizeof line, n);
                    jim_hal_log(JIM_LOG_INFO, "store", line);
                }
                if (state == JIM_YAFFS_STORE_READY) {
                    jim_str_copy(line, sizeof line, "stock area: files loaded ");
                    jim_decimal(n, (int32_t)jim_op1_yaffs_store_loaded());
                    jim_str_append(line, sizeof line, n);
                    jim_hal_log(JIM_LOG_INFO, "store", line);
                }
                if (state == JIM_YAFFS_STORE_FAILED) {
                    jim_hal_log(JIM_LOG_WARN, "store", "stock area unusable: region A only");
                }
            }
            if (jim_op1_yaffs_store_saves() != saves) {
                saves = jim_op1_yaffs_store_saves();
                char line[48], n[12];
                jim_str_copy(line, sizeof line, "saved to the stock area: snapshot ");
                jim_decimal(n, (int32_t)saves);
                jim_str_append(line, sizeof line, n);
                jim_hal_log(JIM_LOG_INFO, "store", line);
            }
            if (state != JIM_YAFFS_STORE_FAILED) { /* region A only if the stock area is unusable */
                logged = jim_op1_nand_store_sequence(); /* its retirement isn't a save */
            } else
#endif
            jim_op1_nand_store_tick(now_ms);
            if (jim_op1_nand_store_sequence() != logged) {
                logged = jim_op1_nand_store_sequence();
                char line[40], n[12];
                jim_str_copy(line, sizeof line, "saved to the NAND: snapshot ");
                jim_decimal(n, (int32_t)logged);
                jim_str_append(line, sizeof line, n);
                jim_hal_log(JIM_LOG_INFO, "store", line);
            }
        }
#endif
        if (jim_os_slot_module(JIM_UNIT_INPUT, 0) == &jim_engine_library) { /* ADR 0009: its orange click's sample */
            const int32_t index = jim_library_take_request(jim_os_slot_state(JIM_UNIT_INPUT, 0));
            if (index >= 0) {
                jim_os_take_sample((uint32_t)index);
            }
        }
        c1 = jim_op1_cycles();
        worst_tick = c1 - c0 > worst_tick ? c1 - c0 : worst_tick;
        static uint32_t next_report = 10000;
        if (now_ms >= next_report) {
            { /* E99: each module's share of the audio time over the last second (ADR 0008), the busy ones */
                static const char *const units[JIM_UNITS] = { "synth", "drum",  "input",    "tape",
                                                              "master", "mixer", "recorder", "clock" };
                char line[160], n[12];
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
                jim_str_append(line, sizeof line, " us");
                jim_hal_log(JIM_LOG_INFO, "loop", line);
                worst_keys = worst_sensors = worst_tick = 0;
            } /* E59: the audio's state every 10 s: blocks rendered, late, loudest sample */
            next_report = now_ms + 10000;
            char line[160], n[12];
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
            jim_str_append(line, sizeof line, " stat ");
            jim_hex(n, *(volatile uint16_t *)0xFFC00830u, 4);
            jim_str_append(line, sizeof line, n);
            jim_str_append(line, sizeof line, " dma ");
            jim_hex(n, *(volatile uint16_t *)0xFFC00D30u, 4);
            jim_str_append(line, sizeof line, n);
            jim_str_append(line, sizeof line, " draw ");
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
    }
}
