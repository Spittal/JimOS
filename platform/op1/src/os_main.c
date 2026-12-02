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
#include "leds.h"
#include "rtc.h"
#include "crash.h"
#include "hal_op1.h"
#include "keys.h"
#include "volume.h"
#include "gauge.h"
#include "jim/os.h"
#include "jim/engines/drive.h"
#include "jim/engines/eq.h"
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

static int vendor_in(uint8_t request, uint16_t value, uint16_t index, uint8_t *out, unsigned max)
{
    if (request == JIM_CRASH_REQUEST) {
        return jim_crash_reply(value, out, max); /* jimos crash (E69) */
    }
    if (request == SCREEN_REQUEST) {
        return jim_hal_op1_screen_reply(value, index, out, max); /* jimos screenshot --target device (E64) */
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

static inline uint32_t cycles(void)
{
    uint32_t value;
    __asm__ volatile("%0 = CYCLES;" : "=d"(value));
    return value;
}

int main(void)
{
    /* E95: the instruction cache first, for the code in SDRAM (op1.ld's .text_sdram, main among it). It is off at
     * every reset, and turned off before every restart and hand-over (restart.c, ramrun.c). */
    const uint32_t imem_at_start = jim_op1_cache_imem();
    jim_op1_watchdog_nmi(); /* first: a hang's reset must find the cache off (op1_restart.h) */
    jim_op1_cache_on();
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
        static uint8_t slow[2u << 20] __attribute__((section(".sdram"), aligned(32)));
        jim_os_memory(fast, sizeof fast, slow, sizeof slow);
        uint32_t scratch_bytes;
        void *scratch = jim_hal_op1_idle_scratch(&scratch_bytes);
        jim_os_idle_scratch(scratch, scratch_bytes); /* E101: idle()'s FFTs in L1, not SDRAM */
        jim_os_catalogue_add(&jim_engine_drive);
        jim_os_catalogue_add(&jim_engine_eq);
    }
    jim_os_set_engine(&jim_engine_sub, synth_state, sizeof synth_state); /* the keyboard plays it (E48) */
    { /* the tape slot (tape.md): its state, and the big memory cleared by memory DMA */
        static uint64_t tape_state[JIM_TAPE_STATE_BYTES / 8u]; /* in L1 (E88 made room) */
        const int cleared = jim_op1_bulk_zero();
        jim_os_set_module(JIM_SLOT_TAPE, &jim_engine_tape, tape_state, sizeof tape_state, cleared == 0 ? jim_op1_bulk : 0,
                          cleared == 0 ? JIM_OP1_BULK_BYTES : 0u);
    }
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
#ifdef JIM_AUDIO_SLAVE_TEST
    /* jimos-os-slavetest (E50): the codec as slave, the SPORT as clock master, outputs on at -24 dB, c4 held. */
    log_number("slave test: codec ", (uint32_t)jim_op1_codec_slave_start(), 0);
    jim_op1_audio_start(1);
    jim_op1_audio_set_gain(32767); /* E65: no knob read in this test */
    log_number("slave test: outputs on ", (uint32_t)jim_op1_codec_outputs_on(), 0);
#else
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
    jim_op1_audio_start(0);      /* E48: samples to SPORT0 */
#endif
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
    }
    jim_op1_usb_on_vendor_in(vendor_in); /* the log: jimos log (E37) */
    jim_op1_usb_on_vendor_out(vendor_out); /* images to run from RAM (jimos run, E45), input events (jimos do, E61) */
    jim_op1_ramrun_set_script(panel.script);
    jim_op1_usb_start();
    jim_hal_log(JIM_LOG_INFO, "usb", "started: JimOS 1209:0001");
    jim_keys_init(); /* the keys and encoders (E39) */
    jim_accel_start(); /* the accelerometer, set up as the stock firmware does (E79) */
#ifdef JIM_AUDIO_SLAVE_TEST
    {
        const jim_input c4 = { JIM_INPUT_KEY_DOWN, (uint8_t)jim_key_from_name("c4"), 0 };
        jim_os_input(&c4, 0); /* held: a tone until the image is replaced */
    }
#endif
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
    uint32_t last = cycles(), now_ms = 0, spare = 0;
    for (;;) {
        jim_op1_usb_service(); /* and the restart request (E34) */
        jim_op1_ramrun_service(); /* and a run from RAM (E45) */
#ifndef JIM_TEST_NMI
        jim_op1_ramrun_feed();    /* the loader's watchdog, if it armed one */
#endif
        jim_op1_audio_service();  /* the next half of the audio ring (E48) */
        if (panel.script == 'S') {
            jim_op1_panel_video_service(); /* the Samsung panel's video streams on (E28) */
        }
        const uint32_t t = cycles();
        spare += t - last; /* 400,000 cycles a millisecond at 400 MHz */
        last = t;
        now_ms += spare / 400000u;
        spare %= 400000u;
        jim_hal_op1_set_time(now_ms);
        jim_crash_tick(now_ms);
        watch_interrupts();
#ifdef JIM_DIAG_INPUTS
        { /* the pin watch (E73): every GPIO input's level; changes logged (at most 300 lines) */
            static uint16_t was[3];
            static int lines = -1;
            uint16_t watched[3], levels[3];
            jim_op1_panel_diag_inputs(watched, levels);
            char line[72], n[8];
            if (lines < 0) {
                lines = 0;
                jim_str_copy(line, sizeof line, "inputs F/G/H ");
                for (int i = 0; i < 3; i++) {
                    jim_hex(n, watched[i], 4);
                    jim_str_append(line, sizeof line, n);
                    jim_str_append(line, sizeof line, i < 2 ? " " : ", levels ");
                }
                for (int i = 0; i < 3; i++) {
                    jim_hex(n, levels[i] & watched[i], 4);
                    jim_str_append(line, sizeof line, n);
                    jim_str_append(line, sizeof line, " ");
                }
                jim_hal_log(JIM_LOG_INFO, "pins", line);
            } else {
                for (int i = 0; i < 3; i++) {
                    const uint16_t changed = (uint16_t)((levels[i] ^ was[i]) & watched[i]);
                    if (changed && lines < 300) {
                        lines++;
                        jim_str_copy(line, sizeof line, i == 0 ? "port F" : i == 1 ? "port G" : "port H");
                        jim_str_append(line, sizeof line, " changed ");
                        jim_hex(n, changed, 4);
                        jim_str_append(line, sizeof line, n);
                        jim_str_append(line, sizeof line, ", now ");
                        jim_hex(n, levels[i] & watched[i], 4);
                        jim_str_append(line, sizeof line, n);
                        jim_hal_log(JIM_LOG_INFO, "pins", line);
                    }
                }
            }
            /* E73b: the switch pulses PG0, the expanders' shared interrupt line, too briefly for the pin polls. Each
             * MCP23017 keeps INTCAP (its pins when it raised the interrupt) until the next one, and INTF (which pin)
             * until INTCAP or GPIO is read: read both of every expander at each PG0 edge, and every 250 ms, and log
             * what is new. */
            static uint16_t intcap[7];
            static uint32_t next_cap;
            static int cap_lines;
            const int edge = lines > 0 && ((levels[1] ^ was[1]) & 1u);
            if ((edge || (int32_t)(now_ms - next_cap) >= 0) && cap_lines < 200) {
                next_cap = now_ms + 250u;
                static const uint8_t expanders[7] = { 0x20, 0x22, 0x23, 0x24, 0x25, 0x26, 0 };
                for (int x = 0; expanders[x]; x++) {
                    uint8_t f[2] = { 0, 0 }, c[2] = { 0, 0 };
                    if (jim_op1_twi_read(expanders[x], 0x0E, f, 2) != JIM_TWI_OK ||
                        jim_op1_twi_read(expanders[x], 0x10, c, 2) != JIM_TWI_OK) {
                        continue;
                    }
                    const uint16_t flags = (uint16_t)(f[0] | f[1] << 8), cap = (uint16_t)(c[0] | c[1] << 8);
                    if (flags || cap != intcap[x]) {
                        cap_lines++;
                        jim_str_copy(line, sizeof line, "0x");
                        jim_hex(n, expanders[x], 2);
                        jim_str_append(line, sizeof line, n);
                        jim_str_append(line, sizeof line, edge ? " at a PG0 edge: INTF " : ": INTF ");
                        jim_hex(n, flags, 4);
                        jim_str_append(line, sizeof line, n);
                        jim_str_append(line, sizeof line, " INTCAP ");
                        jim_hex(n, cap, 4);
                        jim_str_append(line, sizeof line, n);
                        jim_hal_log(JIM_LOG_INFO, "pins", line);
                        intcap[x] = cap;
                    }
                }
            }
            /* E73c: all of 0x20's pins, the noisy A6/B6/A7/B7 included, every 20 ms: is the switch a level? */
            static uint32_t next_20;
            static uint16_t gpio_20;
            static int gpio_lines;
            if ((int32_t)(now_ms - next_20) >= 0 && gpio_lines < 300) {
                next_20 = now_ms + 20u;
                uint8_t g[2];
                if (jim_op1_twi_read(0x20, 0x12, g, 2) == JIM_TWI_OK) {
                    const uint16_t v = (uint16_t)(g[0] | g[1] << 8);
                    if (v != gpio_20) {
                        gpio_lines++;
                        jim_str_copy(line, sizeof line, "0x20 GPIO ");
                        jim_hex(n, v, 4);
                        jim_str_append(line, sizeof line, n);
                        jim_hal_log(JIM_LOG_INFO, "pins", line);
                        gpio_20 = v;
                    }
                }
            }
            for (int i = 0; i < 3; i++) {
                was[i] = levels[i];
            }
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
        if (now_ms >= 5000u && heard_at < 5000u) { /* jimos-os-stalltest (E69): the audio interrupt masked */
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
        uint32_t c0 = cycles();
        jim_keys_poll(now_ms, jim_os_input);
        uint32_t c1 = cycles();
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
        c0 = cycles();
        if (codec_clocked) {
            jim_volume_poll(now_ms); /* the volume knob (E65) */
        }
        jim_gauge_poll(now_ms); /* the battery gauge (E66) */
        jim_accel_poll(now_ms); /* the accelerometer (E79) */
        jim_rtc_poll(now_ms);   /* the real-time clock, read (E82) */
        c1 = cycles();
        worst_sensors = c1 - c0 > worst_sensors ? c1 - c0 : worst_sensors;
        while (injected_tail != injected_head) { /* E61: events sent over USB, as real ones */
            jim_os_input(&injected[injected_tail & 31u], now_ms);
            injected_tail = injected_tail + 1u;
        }
        c0 = cycles();
        jim_os_tick(now_ms);
        c1 = cycles();
        worst_tick = c1 - c0 > worst_tick ? c1 - c0 : worst_tick;
        static uint32_t next_report = 10000;
        if (now_ms >= next_report) {
            { /* E99: each module's share of the audio time over the last second (ADR 0008), the busy ones */
                static const char *const units[JIM_UNITS] = { "synth", "drum", "input", "tape", "master" };
                char line[160], n[12];
                jim_str_copy(line, sizeof line, "per mille:");
                for (unsigned u = 0; u < JIM_UNITS; u++) {
                    for (unsigned p = 0; p <= JIM_CHAIN_MAX; p++) {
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
