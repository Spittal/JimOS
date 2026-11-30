/*
 * The OP-1's controls, as the core sees them: keys and four encoders.
 *
 * Names are op1emu's (gui/ui.json; the owner's choice, 2026-11-30), so a
 * script, a log line and op1emu's own input commands use the same word for
 * the same key. Which expander pin each one is was measured on a unit (E38,
 * docs/hardware/keys.md); the platform translates pins, the core only ever
 * sees these.
 */
#ifndef JIM_INPUT_H
#define JIM_INPUT_H

#include <stdint.h>

typedef enum jim_key {
    JIM_KEY_NONE = 0,
    JIM_KEY_HELP,
    JIM_KEY_TEMPO,
    JIM_KEY_SYNTH, /* the four mode keys, in this order */
    JIM_KEY_DRUM,
    JIM_KEY_TAPE,
    JIM_KEY_MIXER,
    JIM_KEY_T1, /* the four keys under the mode keys */
    JIM_KEY_T2,
    JIM_KEY_T3,
    JIM_KEY_T4,
    JIM_KEY_LIFT,
    JIM_KEY_DROP,
    JIM_KEY_SPLIT,
    JIM_KEY_S1, /* the eight keys s1-s8 */
    JIM_KEY_S2,
    JIM_KEY_S3,
    JIM_KEY_S4,
    JIM_KEY_S5,
    JIM_KEY_S6,
    JIM_KEY_S7,
    JIM_KEY_S8,
    JIM_KEY_SEQ,
    JIM_KEY_REC,
    JIM_KEY_PLAY,
    JIM_KEY_STOP,
    JIM_KEY_LEFT,
    JIM_KEY_RIGHT,
    JIM_KEY_SHIFT,
    JIM_KEY_MIC,
    JIM_KEY_USB, /* the COM key */
    JIM_KEY_ENC1, /* the encoders pressed, enc1 (blue) to enc4 (orange) */
    JIM_KEY_ENC2,
    JIM_KEY_ENC3,
    JIM_KEY_ENC4,
    /* The keyboard: 24 keys, F3 (note 0) to E5, named "f3", "f3#", "g3" ... "e5" */
    JIM_KEY_NOTE_0,
    JIM_KEY_NOTE_LAST = JIM_KEY_NOTE_0 + 23,
    JIM_KEY_COUNT
} jim_key;

/* The encoders, left to right; colours by position: blue, green, white, orange. */
typedef enum jim_encoder {
    JIM_ENCODER_1,
    JIM_ENCODER_2,
    JIM_ENCODER_3,
    JIM_ENCODER_4,
    JIM_ENCODER_COUNT
} jim_encoder;

typedef enum jim_input_kind {
    JIM_INPUT_KEY_DOWN,
    JIM_INPUT_KEY_UP,
    JIM_INPUT_TURN, /* an encoder moved `delta` detents: positive clockwise */
} jim_input_kind;

typedef struct jim_input {
    jim_input_kind kind;
    uint8_t id; /* a jim_key, or a jim_encoder for JIM_INPUT_TURN */
    int8_t delta;
} jim_input;

/* op1emu's names: "synth", "t1", "s3", "f3#", "enc1". "" for an id out of range. A key "enc1" is the encoder
 * pressed; an encoder "enc1" is the same encoder turned. */
const char *jim_key_name(jim_key key);
const char *jim_encoder_name(jim_encoder encoder);
/* The inverse, or JIM_KEY_NONE / JIM_ENCODER_COUNT for an unknown name. Case-sensitive. */
jim_key jim_key_from_name(const char *name);
jim_encoder jim_encoder_from_name(const char *name);

#endif
