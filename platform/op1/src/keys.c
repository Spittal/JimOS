#include "keys.h"

#include "jim/gfx.h"
#include "jim/hal.h"
#include "jim/platform/op1_cycles.h"
#include "jim/platform/op1_twi.h"
#include "keys_decode.h"

#define ENCODER_EXPANDER 0x22u
#define GPIO_PAIR 0x12u /* GPIOA, then GPIOB */
#define FULL_SCAN_MS 100u
/* 0x22 is read every ENCODER_IDLE_US, and every ENCODER_MOVING_US for a while after an encoder moved, from the main
 * loop and between the strips of a screen being drawn (jim_keys_sample): a fast flick crosses a quarter of a
 * quadrature cycle every few milliseconds, and reads further apart than that lose it (2026-12-02). */
#define ENCODER_IDLE_US 4000u
#define ENCODER_MOVING_US 2000u
#define MOVING_US 500000u
#define STATS_US 10000000u

static uint16_t keys_last[JIM_KEYS_EXPANDERS];
static uint16_t encoder_last;
static jim_quad quads[JIM_ENCODER_COUNT];
static uint32_t next_full, scan_turn;
static uint16_t encoder_now;    /* 0x22 as last read */
static int16_t pending[JIM_ENCODER_COUNT]; /* detents read, not yet sent */
static uint32_t read_at, sampled_at, moved_at, stats_at; /* cycles: the last read started, the last one read */
static uint32_t gap_max, fast_steps, moved_any;
static int sampled, encoder_fresh, started, in_flight;

static uint32_t failures, failed_window, failing_in_row; /* E151: failed reads, ever, in the stats window, in a row */
/* E151: a read that fails waited out the I2C driver's 2 ms phase timeout. Retried at once (each strip of a frame
 * samples the encoders, E91), a chip that stopped answering cost 2 ms a strip: frames of 20 ms. A failure now counts
 * as a read (the next waits the interval), and after FAILING_IN_ROW of them reads come FAILING_MS apart. */
#define FAILING_IN_ROW 3u
#define FAILING_US 100000u
#define CLEAR_EVERY 50u /* E153: failing still after a bus clear: another every 50 reads (5 s) */
/* E71: pins no key or encoder uses, watched for the power switch (M3.12): 0x22's other pins and the panel power
 * expander 0x20's (but its A6/B6 and A7/B7, which move on their own, docs/hardware/keys.md). */
#define PANEL_EXPANDER 0x20u
#define PANEL_NOISY 0xC0C0u
static uint16_t encoder_used, panel_last;
/* E73: the power switch is 0x20's A6 (and B6): 1 on, 0 off. A new position counts once three reads in a row (100 ms
 * apart) agree: it bounces when switched on. The first too (E148): a RAM run's first read once read "off" with the
 * switch on (0x22's read failed beside it), and the run went to standby, then restarted into the installed image. */
#define SWITCH_PIN 6u
static int power_switch = -1, switch_seen = -1, switch_reads;

/* E198: the jacks' switches are expander 0x27's (an MCP23008, E84) two pulled-up inputs (the stock set-up: IODIR bits
 * 7-6, GPPU 0xC0; the stock code reads its GPIO register): GP6 the input jack, GP7 the output jack, each 1 with a
 * cable in (measured twice on the unit). Read in the background scan; each change logged. */
#define JACK_EXPANDER 0x27u
#define JACK_GPIO 0x09u
#define JACK_IN 0x40u
#define JACK_OUT 0x80u
#define JACK_PINS (JACK_IN | JACK_OUT)
#define JACKS_SEEN 0x100u
static unsigned jacks_last __attribute__((section(".sdram"))); /* JACKS_SEEN | the pins; 0 before the first read */

static void jacks_read(void)
{
    uint8_t now;
    if (jim_op1_twi_read(JACK_EXPANDER, JACK_GPIO, &now, 1) != JIM_TWI_OK) {
        return;
    }
    const unsigned pins = JACKS_SEEN | (now & JACK_PINS);
    if (pins == jacks_last) {
        return;
    }
    jacks_last = pins;
    char line[64], hex[4];
    jim_str_copy(line, sizeof line, "input ");
    jim_str_append(line, sizeof line, (pins & JACK_IN) ? "plugged" : "empty");
    jim_str_append(line, sizeof line, ", output ");
    jim_str_append(line, sizeof line, (pins & JACK_OUT) ? "plugged" : "empty");
    jim_str_append(line, sizeof line, " (0x27 GPIO ");
    jim_hex(hex, now, 2);
    jim_str_append(line, sizeof line, hex);
    jim_str_append(line, sizeof line, ")");
    jim_hal_log(JIM_LOG_INFO, "jacks", line);
}

static void switch_read(uint16_t panel)
{
    const int now = (int)((panel >> SWITCH_PIN) & 1u);
    switch_reads = now == switch_seen ? switch_reads + 1 : 1;
    switch_seen = now;
    if (switch_reads >= 3) { /* -1 until then: unknown, nothing done (os_main.c) */
        power_switch = now;
    }
}

int jim_keys_power_switch(void)
{
    return power_switch;
}
static int panel_ok;
static unsigned unmapped_lines;

static void log_unmapped(uint8_t device, uint16_t was, uint16_t now, uint16_t watched)
{
    const uint16_t changed = (uint16_t)((was ^ now) & watched);
    if (!changed || unmapped_lines >= 200u) { /* enough to see a switch move, not a flood */
        return;
    }
    unmapped_lines++;
    char line[64], hex[6];
    jim_str_copy(line, sizeof line, "unmapped pins of 0x");
    jim_hex(hex, device, 2);
    jim_str_append(line, sizeof line, hex);
    jim_str_append(line, sizeof line, " changed ");
    jim_hex(hex, changed, 4);
    jim_str_append(line, sizeof line, hex);
    jim_str_append(line, sizeof line, ", now ");
    jim_hex(hex, now, 4);
    jim_str_append(line, sizeof line, hex);
    jim_hal_log(JIM_LOG_INFO, "keys", line);
}

static void read_failed(uint8_t device)
{
    failed_window++;
    if (failures++ < 8) { /* say it, but not thousands of times (and a count every 10 s: jim_keys_poll) */
        char line[40], hex[4];
        jim_str_copy(line, sizeof line, "read failed: 0x");
        jim_hex(hex, device, 2);
        jim_str_append(line, sizeof line, hex);
        jim_hal_log(JIM_LOG_WARN, "keys", line);
    }
}

static int read_pair(uint8_t device, uint16_t *out)
{
    uint8_t bytes[2];
    const jim_twi_status status = jim_op1_twi_read(device, GPIO_PAIR, bytes, 2);
    if (status != JIM_TWI_OK) {
        read_failed(device);
        return 0;
    }
    *out = (uint16_t)(bytes[0] | bytes[1] << 8);
    return 1;
}

static unsigned bit(uint16_t v, unsigned n)
{
    return (v >> n) & 1u;
}

void jim_keys_init(void)
{
    read_pair(ENCODER_EXPANDER, &encoder_last);
    for (unsigned e = 0; e < JIM_ENCODER_COUNT; e++) {
        const jim_encoder_pins *p = &jim_keys_encoder_pins[e];
        jim_quad_init(&quads[e], bit(encoder_last, p->first), bit(encoder_last, p->second));
        encoder_used |= (uint16_t)(1u << p->first | 1u << p->second | 1u << p->press);
    }
    for (unsigned x = 0; x < JIM_KEYS_EXPANDERS; x++) {
        encoder_used |= (uint16_t)(1u << jim_keys_interrupt_bit(x));
    }
    panel_ok = read_pair(PANEL_EXPANDER, &panel_last);
    if (panel_ok) {
        switch_read(panel_last);
    }
    for (unsigned x = 0; x < JIM_KEYS_EXPANDERS; x++) {
        keys_last[x] = 0xFFFFu; /* nothing held, if the read fails */
        read_pair((uint8_t)(JIM_KEYS_EXPANDER_FIRST + x), &keys_last[x]);
    }
    char line[48], hex[6];
    jim_str_copy(line, sizeof line, "ready: 0x22=");
    jim_hex(hex, encoder_last, 4);
    jim_str_append(line, sizeof line, hex);
    for (unsigned x = 0; x < JIM_KEYS_EXPANDERS; x++) {
        jim_str_append(line, sizeof line, " ");
        jim_hex(hex, keys_last[x], 4);
        jim_str_append(line, sizeof line, hex);
    }
    jim_hal_log(JIM_LOG_INFO, "keys", line);
}

static void key_event(jim_key key, int down, uint32_t now_ms, jim_keys_sink sink)
{
    if (key == JIM_KEY_NONE) {
        return;
    }
    const jim_input event = { down ? JIM_INPUT_KEY_DOWN : JIM_INPUT_KEY_UP, (uint8_t)key, 0 };
    jim_keys_log_turns(now_ms); /* the turns before it, logged before it (issue #106) */
    sink(&event, now_ms);
}

static void scan_expander(unsigned x, uint32_t now_ms, jim_keys_sink sink)
{
    uint16_t now;
    if (!read_pair((uint8_t)(JIM_KEYS_EXPANDER_FIRST + x), &now)) {
        return;
    }
    const uint16_t changed = (uint16_t)(now ^ keys_last[x]);
    uint16_t unmapped = 0;
    for (unsigned b = 0; b < 16; b++) {
        if (jim_keys_pin_key(x, b) == JIM_KEY_NONE) {
            unmapped |= (uint16_t)(1u << b);
        } else if (changed & (1u << b)) {
            key_event(jim_keys_pin_key(x, b), !bit(now, b), now_ms, sink); /* active low */
        }
    }
    log_unmapped((uint8_t)(JIM_KEYS_EXPANDER_FIRST + x), keys_last[x], now, unmapped);
    keys_last[x] = now;
}

/* E151: a failure counts as a read (the next waits the interval); after FAILING_IN_ROW of them, reads come FAILING_MS
 * apart, and E153's bus clear. */
static void encoders_failed(void)
{
    read_failed(ENCODER_EXPANDER);
    failing_in_row++;
    if (failing_in_row % CLEAR_EVERY == FAILING_IN_ROW) { /* E153: a device stuck mid-byte: TE-BOOT's bus clear */
        jim_twi_status status;
        const uint16_t stat = jim_op1_twi_failed_stat(&status);
        jim_op1_twi_bus_clear();
        char line[64], hex[6];
        jim_str_copy(line, sizeof line, "bus cleared: reads failing, master stat ");
        jim_hex(hex, stat, 4);
        jim_str_append(line, sizeof line, hex);
        jim_str_append(line, sizeof line, status == JIM_TWI_TIMEOUT ? " timeout" : " nack");
        jim_hal_log(JIM_LOG_WARN, "keys", line);
    }
}

/* 0x22 as read at `at` (cycles): what turned is kept for jim_keys_poll. */
static void encoders_read(uint16_t enc, uint32_t at)
{
    failing_in_row = 0;
    if (sampled && at - moved_at < MOVING_US * JIM_OP1_CYCLES_PER_US && at - sampled_at > gap_max) {
        gap_max = at - sampled_at; /* only while turning: the gaps that matter */
    }
    sampled = 1;
    sampled_at = at;
    for (unsigned e = 0; e < JIM_ENCODER_COUNT; e++) {
        const jim_encoder_pins *p = &jim_keys_encoder_pins[e];
        const uint8_t was = quads[e].phase;
        pending[e] = (int16_t)(pending[e] + jim_quad_update(&quads[e], bit(enc, p->first), bit(enc, p->second)));
        if (quads[e].phase != was) {
            moved_at = at;
            moved_any = 1;
            fast_steps += quads[e].fast;
        }
    }
    encoder_now = enc;
    encoder_fresh = 1;
}

/* M3.7 (E181): the read started last, if it has finished. The pins are as they were when it started (the address
 * phase is about 0.25 ms of the 0.6). */
static void encoders_collect(void)
{
    if (!in_flight) {
        return;
    }
    uint8_t bytes[2];
    const jim_twi_status status = jim_op1_twi_read_result(bytes);
    if (status == JIM_TWI_BUSY) {
        return;
    }
    in_flight = 0;
    if (status == JIM_TWI_OK) {
        encoders_read((uint16_t)(bytes[0] | bytes[1] << 8), read_at);
    } else {
        encoders_failed();
    }
}

/* M3.7 (E181): a read of 0x22 started if one is due; the TWI's interrupt runs it while drawing goes on (E180: the
 * blocking reads between strips were 2.4 ms of a frame). */
static void encoders_start(void)
{
    const uint32_t now = jim_op1_cycles();
    if (!started) {
        started = 1;
        moved_at = now - MOVING_US * JIM_OP1_CYCLES_PER_US; /* not moving yet */
        stats_at = now;
        read_at = now - FAILING_US * JIM_OP1_CYCLES_PER_US; /* due at once */
    }
    if (in_flight) {
        return;
    }
    const uint32_t interval = failing_in_row >= FAILING_IN_ROW ? FAILING_US
                              : now - moved_at < MOVING_US * JIM_OP1_CYCLES_PER_US ? ENCODER_MOVING_US
                                                                                    : ENCODER_IDLE_US;
    if (now - read_at < interval * JIM_OP1_CYCLES_PER_US) {
        return;
    }
    const jim_twi_status status = jim_op1_twi_read_start(ENCODER_EXPANDER, GPIO_PAIR, 2);
    if (status == JIM_TWI_BUSY) {
        return; /* not ours (E392: the volume knob's read is running, or its result not yet taken): the next call */
    }
    read_at = now; /* E151: a failure waits too */
    if (status == JIM_TWI_OK) {
        in_flight = 1;
    } else {
        encoders_failed();
    }
}

void jim_keys_sample(void)
{
    encoders_collect();
    encoders_start();
}

/* E190: the turns in the log, for `jimos watch`'s drawing of the unit and `jimos record`'s sessions (as os.c logs
 * keys), summed: a line an encoder at most every TURN_LOG_MS, so turning fast doesn't fill the log. A key's line waits
 * for the turns before it (jim_keys_log_turns, issue #106): a turn made with shift held is logged before shift's up. */
#define TURN_LOG_MS 100u
static int16_t turn_logged[JIM_ENCODER_COUNT];
static uint32_t turn_logged_at;

static void log_turns(uint32_t now_ms, int now)
{
    if (!now && now_ms - turn_logged_at < TURN_LOG_MS) {
        return;
    }
    for (unsigned e = 0; e < JIM_ENCODER_COUNT; e++) {
        if (!turn_logged[e]) {
            continue;
        }
        char line[32], number[12];
        jim_str_copy(line, sizeof line, jim_key_name((jim_key)(JIM_KEY_ENC1 + e)));
        jim_str_append(line, sizeof line, turn_logged[e] > 0 ? " turned +" : " turned ");
        jim_decimal(number, turn_logged[e]);
        jim_str_append(line, sizeof line, number);
        jim_hal_log(JIM_LOG_DEBUG, "input", line);
        turn_logged[e] = 0;
        turn_logged_at = now_ms;
    }
}

void jim_keys_log_turns(uint32_t now_ms)
{
    log_turns(now_ms, 1);
}

void jim_keys_note_turn(unsigned encoder, int detents)
{
    if (encoder < JIM_ENCODER_COUNT) {
        turn_logged[encoder] = (int16_t)(turn_logged[encoder] + detents);
    }
}

void jim_keys_poll(uint32_t now_ms, jim_keys_sink sink)
{
    encoders_collect();
    if (!sampled) {
        encoders_start();
        return;
    }
    const uint16_t enc = encoder_now;
    for (unsigned e = 0; e < JIM_ENCODER_COUNT; e++) {
        const jim_encoder_pins *p = &jim_keys_encoder_pins[e];
        while (pending[e]) {
            const int d = pending[e] > 127 ? 127 : pending[e] < -127 ? -127 : pending[e];
            const jim_input event = { JIM_INPUT_TURN, (uint8_t)e, (int8_t)d };
            sink(&event, now_ms);
            pending[e] = (int16_t)(pending[e] - d);
            turn_logged[e] = (int16_t)(turn_logged[e] + d);
        }
        if (bit(enc ^ encoder_last, p->press)) {
            key_event((jim_key)(JIM_KEY_ENC1 + e), !bit(enc, p->press), now_ms, sink);
        }
    }
    log_turns(now_ms, 0);
    const uint32_t now = jim_op1_cycles();
    if (now - stats_at >= STATS_US * JIM_OP1_CYCLES_PER_US) {
        stats_at = now;
        if (moved_any) { /* how far apart the reads were while an encoder turned (E91) */
            char line[64], number[12];
            jim_str_copy(line, sizeof line, "encoders: reads at most ");
            jim_decimal(number, (int32_t)(gap_max / JIM_OP1_CYCLES_PER_US));
            jim_str_append(line, sizeof line, number);
            jim_str_append(line, sizeof line, " us apart, fast steps ");
            jim_decimal(number, (int32_t)fast_steps);
            jim_str_append(line, sizeof line, number);
            jim_hal_log(JIM_LOG_INFO, "keys", line);
        }
        if (failed_window) { /* E151: a chip not answering, seen however long it lasts */
            char line[48], number[12];
            jim_str_copy(line, sizeof line, "reads failed in 10 s: ");
            jim_decimal(number, (int32_t)failed_window);
            jim_str_append(line, sizeof line, number);
            jim_str_append(line, sizeof line, ", stat ");
            jim_hex(number, jim_op1_twi_failed_stat(0), 4);
            jim_str_append(line, sizeof line, number);
            jim_hal_log(JIM_LOG_WARN, "keys", line);
            failed_window = 0;
        }
        gap_max = 0;
        fast_steps = 0;
        moved_any = 0;
    }
    log_unmapped(ENCODER_EXPANDER, encoder_last, enc, (uint16_t)~encoder_used);
    encoder_last = enc;
    const int fresh = encoder_fresh; /* the key expanders' lines as read since the last poll, not seen before */
    encoder_fresh = 0;
    /* The safety net (a missed interrupt line) and the power switch: the panel expander and each key expander once
     * every FULL_SCAN_MS, one of them at a time, so a poll never stalls the main loop with a burst of reads (E92:
     * all five at once were 4.5 ms). */
    int background = -1; /* 0: the panel expander, 1-4: key expander 0-3, 5: the jacks (E198) */
    if ((int32_t)(now_ms - next_full) >= 0) {
        background = (int)scan_turn;
        scan_turn = (scan_turn + 1u) % (JIM_KEYS_EXPANDERS + 2u);
        next_full = now_ms + FULL_SCAN_MS / (JIM_KEYS_EXPANDERS + 2u);
    }
    if (background == JIM_KEYS_EXPANDERS + 1) {
        jacks_read();
    }
    if (background == 0) {
        uint16_t panel;
        if (panel_ok && read_pair(PANEL_EXPANDER, &panel)) {
            log_unmapped(PANEL_EXPANDER, panel_last, panel, (uint16_t)~PANEL_NOISY);
            panel_last = panel;
            switch_read(panel);
        }
    }
    for (unsigned x = 0; x < JIM_KEYS_EXPANDERS; x++) {
        if (background == (int)x + 1 || (fresh && !bit(enc, jim_keys_interrupt_bit(x)))) { /* it has news */
            scan_expander(x, now_ms, sink);
        }
    }
    encoders_start(); /* after the blocking reads above, so they don't wait for it */
}

int jim_keys_jacks(void)
{
    if (!jacks_last) {
        return -1; /* not read yet */
    }
    return ((jacks_last & JACK_IN) ? JIM_JACK_IN : 0) | ((jacks_last & JACK_OUT) ? JIM_JACK_OUT : 0);
}
