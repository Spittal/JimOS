/*
 * The drumsynth: a drum synth with a kit of 24 keys, each with its own eight controls (E98). A synth-kind module for the
 * drum slot: a note plays the key, the encoders edit the key played last.
 */
#ifndef JIM_ENGINES_DRUMSYNTH_H
#define JIM_ENGINES_DRUMSYNTH_H

#include "jim/module.h"

#define JIM_DRUMSYNTH_KEYS 24u
#define JIM_DRUMSYNTH_NOTE_BASE 36u /* note 36 is key 0 (the shell's drum mode sends 36 + key); others: note mod 24 */

/* A key's controls: the encoders, then the same with shift. */
enum {
    JIM_DRUMSYNTH_PITCH,  /* blue: the body's pitch, C1 (33 Hz) to C8 (4.2 kHz) */
    JIM_DRUMSYNTH_DECAY,  /* green: time to -60 dB, 10 ms to 2 s */
    JIM_DRUMSYNTH_SWEEP,  /* white: how far above its pitch the body starts, 0 to 4 octaves, falling 8x faster than it decays */
    JIM_DRUMSYNTH_NOISE,  /* orange: body (0) to noise (max) */
    JIM_DRUMSYNTH_COLOUR, /* shift + blue: the noise's band-pass, 65 Hz to 13 kHz */
    JIM_DRUMSYNTH_SHAPE,  /* shift + green: the body, sine (0) to nearly square */
    JIM_DRUMSYNTH_CHOKE,  /* shift + white: choke group, off, 1, 2 or 3: a hit cuts the other keys of its group */
    JIM_DRUMSYNTH_DRIVE,  /* shift + orange: saturation */
};

extern const jim_module jim_engine_drumsynth;

/* For tests and tools (main loop): the key the encoders edit, a key's control (0..32767), voices sounding. */
unsigned jim_drumsynth_current_key(const void *state);
int32_t jim_drumsynth_control(const void *state, unsigned key, unsigned control);
unsigned jim_drumsynth_voices_sounding(const void *state);

#endif
