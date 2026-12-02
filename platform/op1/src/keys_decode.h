/*
 * The OP-1's key pins and encoder decoding (E38, docs/hardware/keys.md).
 * Plain C, so the host tests it (tests/test_keys_decode.c).
 */
#ifndef JIM_KEYS_DECODE_H
#define JIM_KEYS_DECODE_H

#include <stdint.h>

#include "jim/input.h"

/* The key expanders 0x23-0x26 as indexes 0-3; bit 0-7 port A, 8-15 port B. */
#define JIM_KEYS_EXPANDER_FIRST 0x23u
#define JIM_KEYS_EXPANDERS 4u

/* The key at an expander's pin, or JIM_KEY_NONE. Keys are active low. */
jim_key jim_keys_pin_key(unsigned expander, unsigned bit);

/* Expander 0x22: the encoders' quadrature pins (first, second: the first leads clockwise), their presses, and
 * the key expanders' interrupt lines (active low). */
typedef struct jim_encoder_pins {
    uint8_t first, second, press; /* bits of 0x22's GPIOA/B */
} jim_encoder_pins;
extern const jim_encoder_pins jim_keys_encoder_pins[JIM_ENCODER_COUNT];
/* The 0x22 bit that goes low while key expander `expander` (0-3) has a change to report. */
unsigned jim_keys_interrupt_bit(unsigned expander);

/*
 * Quadrature: the encoders rest at 00 and at 11, one detent a half cycle; clockwise the first pin leads:
 * 00 -> 10 -> 11 -> 01 -> 00. jim_quad_update takes the pins' levels and returns the detents completed (signed,
 * positive clockwise). A step that skips a state (both pins changed between reads) counts two quarters in the
 * direction of the last step. While the encoder spins fast (the last step was two quarters or more), a step that
 * looks like one quarter back is three forward: a fast flick, read every few milliseconds, crosses three quarters
 * between reads, and read as one back it cancelled itself (the owner, 2026-12-02: "a fast short flick doesn't do
 * anything").
 */
typedef struct jim_quad {
    uint8_t phase; /* 0: 00, 1: 10, 2: 11, 3: 01 */
    int8_t quarters, last;
    uint8_t fast; /* the last step was two quarters or more */
} jim_quad;
void jim_quad_init(jim_quad *q, unsigned first, unsigned second);
int jim_quad_update(jim_quad *q, unsigned first, unsigned second);

#endif
