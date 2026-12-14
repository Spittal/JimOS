/* Value (from the follower, E356): a modulator that moves its target by a value it reads from the unit: how loud the
 * live sound, a tape track or the master is (the levels and output services), an envelope played by the channel's
 * notes, the last note's velocity or pitch, the accelerometer's tilt (motion), the volume knob (output), or USB MIDI's
 * mod wheel, pressure and bend (midi). Whatever the source, it is made louder by the gain and followed at the attack's
 * and release's speed; the envelope is its own (attack, decay, sustain, release). Its page is the UI kit's blocks
 * under a picture of the source and what it moves scrolling past. */
#ifndef JIM_ENGINES_VALUE_H
#define JIM_ENGINES_VALUE_H

#include "jim/module.h"

/* Its parameters, the encoders' order (the LFO's: the module's two, then the host's target and its parameter, 2 and
 * 3). All but the amount are endless: the module keeps them (save, load), as the shift page's names change with the
 * source (controls()). */
enum {
    VALUE_PARAM_SOURCE,  /* blue, endless: a source a detent (the list below, the tape's tracks last).
                          * A PARAM event: i * Q15_MAX / (VALUE_SOURCES - 1) is source i */
    VALUE_PARAM_AMOUNT,  /* green: -100% (0) through none (the middle) to +100% (max) of the parameter's range at full */
    VALUE_PARAM_SHIFT_1 = 4, /* shift + blue: attack, 1 ms to 1 s */
    VALUE_PARAM_SHIFT_2, /* shift + green: release (10 ms to 5 s); the envelope's decay */
    VALUE_PARAM_SHIFT_3, /* shift + white: gain (0 to +24 dB); the envelope's sustain (0 to 100%) */
    VALUE_PARAM_SHIFT_4, /* shift + orange: the envelope's release; nothing for the other sources */
};

/* The sources: an id each, saved. The tracks are 1..16 (track n). */
enum {
    VALUE_LIVE = 0,      /* the live sound's level (levels) */
    VALUE_TRACK_1 = 1,   /* .. VALUE_TRACK_1 + 15: a tape track's level (levels) */
    VALUE_MASTER = 17,   /* the master's level (output) */
    VALUE_ENVELOPE,      /* an ADSR played by the channel's notes */
    VALUE_VELOCITY,      /* the last note's velocity */
    VALUE_NOTE,          /* the last note's pitch: C4 none, four octaves either way full */
    VALUE_TILT_X,        /* the accelerometer, 1 g full (motion) */
    VALUE_TILT_Y,
    VALUE_TILT_Z,
    VALUE_VOLUME,        /* the volume knob (output) */
    VALUE_MOD_WHEEL,     /* USB MIDI's controller 1, any channel (midi) */
    VALUE_PRESSURE,      /* USB MIDI's channel pressure */
    VALUE_BEND,          /* USB MIDI's pitch bend */
    VALUE_SOURCES
};

#define VALUE_HISTORY 96u /* the picture's points, one every VALUE_STEP frames: 2.2 s */
#define VALUE_STEP 1024u

extern const jim_module jim_engine_value;

#endif
