#include "keys_decode.h"

/* Measured on a unit (E38); the same as op1emu's gui/ui.json. Names are jim/input.h's (op1emu's). */
static const char *const pin_names[JIM_KEYS_EXPANDERS][16] = {
    /* 0x23 */ { "help", "tempo", "synth", "drum", "tape", "mixer", "t1", "t2",
                 "t3", "t4", "lift", "drop", "split", "f3#", "g3#", "a3#" },
    /* 0x24 */ { "s4", "s5", "s6", "s7", "s8", "seq", "d4#", "f4#",
                 "g4#", "a4#", "c5#", "d5#", "c4", "d4", "e4", "f4" },
    /* 0x25 */ { "c4#", "rec", "play", "stop", "left", "right", "shift", "f3",
                 "g3", "a3", "b3", "mic", "usb", "s1", "s2", "s3" },
    /* 0x26 */ { "g4", "a4", "b4", "c5", "d5", "e5", "", "",
                 "", "", "", "", "", "", "", "" },
};

/* 0x22: bits 0-7 GPIOA, 8-15 GPIOB. */
const jim_encoder_pins jim_keys_encoder_pins[JIM_ENCODER_COUNT] = {
    { 8, 9, 12 },  /* enc1 (blue): B0/B1, press B4 */
    { 10, 11, 13 }, /* enc2 (green): B2/B3, press B5 */
    { 4, 5, 14 },  /* enc3 (white): A4/A5, press B6 */
    { 6, 7, 15 },  /* enc4 (orange): A6/A7, press B7 */
};

static const uint8_t interrupt_bits[JIM_KEYS_EXPANDERS] = { 0, 1, 3, 2 }; /* 0x23 A0, 0x24 A1, 0x25 A3, 0x26 A2 */

jim_key jim_keys_pin_key(unsigned expander, unsigned bit)
{
    if (expander >= JIM_KEYS_EXPANDERS || bit >= 16 || !pin_names[expander][bit][0]) {
        return JIM_KEY_NONE;
    }
    return jim_key_from_name(pin_names[expander][bit]);
}

unsigned jim_keys_interrupt_bit(unsigned expander)
{
    return expander < JIM_KEYS_EXPANDERS ? interrupt_bits[expander] : 0;
}

static uint8_t phase_of(unsigned first, unsigned second)
{
    static const uint8_t phases[4] = { 0, 3, 1, 2 }; /* index: first << 1 | second -> 00:0, 01:3, 10:1, 11:2 */
    return phases[(first ? 2u : 0u) | (second ? 1u : 0u)];
}

void jim_quad_init(jim_quad *q, unsigned first, unsigned second)
{
    q->phase = phase_of(first, second);
    q->quarters = 0;
    q->last = 1;
    q->fast = 0;
}

int jim_quad_update(jim_quad *q, unsigned first, unsigned second)
{
    const uint8_t phase = phase_of(first, second);
    const unsigned step = (unsigned)(phase - q->phase) & 3u;
    q->phase = phase;
    int moved; /* quarters, signed */
    if (step == 0) {
        moved = 0;
    } else if (step == 2) {
        moved = 2 * q->last;
    } else if (q->fast && (step == 3) == (q->last > 0)) {
        moved = 3 * q->last; /* spinning fast: three quarters on, not one back */
    } else {
        moved = step == 1 ? 1 : -1;
    }
    if (moved != 0) {
        q->last = (int8_t)(moved > 0 ? 1 : -1);
    }
    q->fast = (uint8_t)(moved >= 2 || moved <= -2);
    q->quarters = (int8_t)(q->quarters + moved);
    if (phase == 0 || phase == 2) { /* a detent: whole half cycles out */
        const int detents = q->quarters / 2;
        q->quarters = (int8_t)(q->quarters - detents * 2);
        return detents;
    }
    return 0;
}
