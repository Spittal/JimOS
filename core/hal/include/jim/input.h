/*
 * The OP-1's controls, as the core sees them: keys and four encoders. The
 * names are the panel's. Which expander pin is which key is M3.4's job
 * (docs/plans/m3-hardware-baseline.md); the platform translates, the core
 * only ever sees these.
 */
#ifndef JIM_INPUT_H
#define JIM_INPUT_H

#include <stdint.h>

typedef enum jim_key {
    JIM_KEY_NONE = 0,
    /* Top left */
    JIM_KEY_HELP,
    JIM_KEY_METRONOME,
    /* Mode keys */
    JIM_KEY_SYNTH,
    JIM_KEY_DRUM,
    JIM_KEY_TAPE,
    JIM_KEY_MIXER,
    /* Under the screen */
    JIM_KEY_T1,
    JIM_KEY_T2,
    JIM_KEY_T3,
    JIM_KEY_T4,
    /* Tape and transport */
    JIM_KEY_LIFT,
    JIM_KEY_DROP,
    JIM_KEY_SPLIT,
    JIM_KEY_LEFT,
    JIM_KEY_RIGHT,
    JIM_KEY_RECORD,
    JIM_KEY_PLAY,
    JIM_KEY_STOP,
    /* Left column */
    JIM_KEY_SEQUENCER,
    JIM_KEY_MIC,
    JIM_KEY_COM,
    JIM_KEY_SHIFT,
    JIM_KEY_OCTAVE_DOWN,
    JIM_KEY_OCTAVE_UP,
    /* Encoders pressed */
    JIM_KEY_BLUE_PRESS,
    JIM_KEY_GREEN_PRESS,
    JIM_KEY_WHITE_PRESS,
    JIM_KEY_ORANGE_PRESS,
    /* The keyboard: two octaves, lowest key first */
    JIM_KEY_NOTE_0,
    JIM_KEY_NOTE_LAST = JIM_KEY_NOTE_0 + 23,
    JIM_KEY_COUNT
} jim_key;

typedef enum jim_encoder {
    JIM_ENCODER_BLUE,
    JIM_ENCODER_GREEN,
    JIM_ENCODER_WHITE,
    JIM_ENCODER_ORANGE,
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

/* "synth", "t1", "note12", "blue": lower case, no spaces. "" for an id out of range. */
const char *jim_key_name(jim_key key);
const char *jim_encoder_name(jim_encoder encoder);
/* The inverse, or JIM_KEY_NONE / JIM_ENCODER_COUNT for an unknown name. Case-sensitive. */
jim_key jim_key_from_name(const char *name);
jim_encoder jim_encoder_from_name(const char *name);

#endif
