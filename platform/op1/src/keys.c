#include "keys.h"

#include "jim/gfx.h"
#include "jim/hal.h"
#include "jim/platform/op1_twi.h"
#include "keys_decode.h"

#define ENCODER_EXPANDER 0x22u
#define GPIO_PAIR 0x12u /* GPIOA, then GPIOB */
#define ENCODER_MS 5u
#define FULL_SCAN_MS 100u

static uint16_t keys_last[JIM_KEYS_EXPANDERS];
static uint16_t encoder_last;
static jim_quad quads[JIM_ENCODER_COUNT];
static uint32_t next_encoder, next_full;
static uint32_t failures;
/* E71: pins no key or encoder uses, watched for the power switch (M3.12): 0x22's other pins and the panel power
 * expander 0x20's (but its A6/B6 and A7/B7, which move on their own, docs/hardware/keys.md). */
#define PANEL_EXPANDER 0x20u
#define PANEL_NOISY 0xC0C0u
static uint16_t encoder_used, panel_last;
/* E73: the power switch is 0x20's A6 (and B6): 1 on, 0 off. A new position counts once three reads in a row (100 ms
 * apart) agree: it bounces when switched on. */
#define SWITCH_PIN 6u
static int power_switch = -1, switch_seen = -1, switch_reads;

static void switch_read(uint16_t panel)
{
    const int now = (int)((panel >> SWITCH_PIN) & 1u);
    switch_reads = now == switch_seen ? switch_reads + 1 : 1;
    switch_seen = now;
    if (switch_reads >= 3 || power_switch < 0) {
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

static int read_pair(uint8_t device, uint16_t *out)
{
    uint8_t bytes[2];
    const jim_twi_status status = jim_op1_twi_read(device, GPIO_PAIR, bytes, 2);
    if (status != JIM_TWI_OK) {
        if (failures++ < 8) { /* say it, but not thousands of times */
            char line[40], hex[4];
            jim_str_copy(line, sizeof line, "read failed: 0x");
            jim_hex(hex, device, 2);
            jim_str_append(line, sizeof line, hex);
            jim_hal_log(JIM_LOG_WARN, "keys", line);
        }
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

void jim_keys_poll(uint32_t now_ms, jim_keys_sink sink)
{
    if ((int32_t)(now_ms - next_encoder) < 0) {
        return;
    }
    next_encoder = now_ms + ENCODER_MS;
    uint16_t enc;
    if (!read_pair(ENCODER_EXPANDER, &enc)) {
        return;
    }
    for (unsigned e = 0; e < JIM_ENCODER_COUNT; e++) {
        const jim_encoder_pins *p = &jim_keys_encoder_pins[e];
        const int detents = jim_quad_update(&quads[e], bit(enc, p->first), bit(enc, p->second));
        if (detents) {
            const jim_input event = { JIM_INPUT_TURN, (uint8_t)e, (int8_t)detents };
            sink(&event, now_ms);
        }
        if (bit(enc ^ encoder_last, p->press)) {
            key_event((jim_key)(JIM_KEY_ENC1 + e), !bit(enc, p->press), now_ms, sink);
        }
    }
    log_unmapped(ENCODER_EXPANDER, encoder_last, enc, (uint16_t)~encoder_used);
    encoder_last = enc;
    const int full = (int32_t)(now_ms - next_full) >= 0;
    if (full) {
        next_full = now_ms + FULL_SCAN_MS;
        uint16_t panel;
        if (panel_ok && read_pair(PANEL_EXPANDER, &panel)) {
            log_unmapped(PANEL_EXPANDER, panel_last, panel, (uint16_t)~PANEL_NOISY);
            panel_last = panel;
            switch_read(panel);
        }
    }
    for (unsigned x = 0; x < JIM_KEYS_EXPANDERS; x++) {
        if (full || !bit(enc, jim_keys_interrupt_bit(x))) { /* its interrupt line is low: it has news */
            scan_expander(x, now_ms, sink);
        }
    }
}
