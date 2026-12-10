/*
 * The core's signals (ADR 0017): what the OS shows and acts on, each a named value with one revision for them all.
 *
 * A signal is fed by whoever knows it: the shell from the shared state (ADR 0012) each pass, from the platform (the
 * jacks, the battery) as it polls, or from the OS's own settings. Feeding the same value again does nothing. A new
 * value bumps the revision and runs the signal's effects, there and then (main loop).
 *
 * Views don't subscribe: they read signals (or the state) when they draw, and the shell draws again whenever the
 * revision has moved since its last frame. So anything a signal feeds is on screen at the next frame, whoever
 * changed it, and no sender needs to know which page is showing.
 *
 * Effects are what a change does beyond the screen (the input jack choosing the line in, the output jack turning the
 * speaker off, the input's route switching the platform's input): registered at start, at most JIM_SIGNAL_EFFECTS in all. An effect may feed other signals or post
 * actions; it must not feed its own signal.
 *
 * Main loop only.
 */
#ifndef JIM_OS_SIGNAL_H
#define JIM_OS_SIGNAL_H

#include <stdint.h>

typedef enum {
    /* from the shared state (ADR 0012), fed by the shell each pass */
    JIM_SIGNAL_TEMPO,        /* the tempo asked for | the clock's BPM << 16 (x100 each) */
    JIM_SIGNAL_RATE,         /* the playback rate, Q16 */
    JIM_SIGNAL_TRANSPORT,    /* running | beats a bar << 1 | armed << 6 | recording << 7 */
    JIM_SIGNAL_INPUT_SOURCE, /* the inputs list's row in use */
    JIM_SIGNAL_INPUT_MONITOR,
    JIM_SIGNAL_INPUT_GAIN,   /* the gain applied, half dB (16 bits) | the gain asked << 16 */
    JIM_SIGNAL_INPUT_ROUTE,  /* E212: JIM_ROUTE_*, the platform's input the input module hears */
    JIM_SIGNAL_RADIO,        /* E212, E243: the radio service's state, packed (services.c): the frequency, signal, busy */
    /* from the platform */
    JIM_SIGNAL_JACKS,        /* JIM_JACK_IN | JIM_JACK_OUT (jim/hal.h), once the platform can tell */
    JIM_SIGNAL_BATTERY,      /* percent, -1 none */
    JIM_SIGNAL_CHARGING,     /* 1, 0, -1 can't tell */
    JIM_SIGNAL_POWER,        /* E244, E277: the power service's other facts: low | USB cable power << 1 | a computer << 2 */
    JIM_SIGNAL_TIME,         /* E245: the time service's state to the minute: minute of the day | day << 11 | month << 16
                              * | (year - 2000) << 20 | set << 28 (the seconds aren't signalled) */
    JIM_SIGNAL_USB_OUT,      /* E247: 1 a computer hears the input over USB audio, 0 the master (the setting) */
    JIM_SIGNAL_VOLUME,       /* E247: the volume knob, 0-1000, -1 none (the output service's) */
    JIM_SIGNAL_SCREEN,       /* E258: the safe area (the screen service's): the pixels hidden left | top << 8 |
                              * right << 16 | bottom << 24 */
    /* the OS's own */
    JIM_SIGNAL_LOAD_SHOWN,   /* the bottom bar's load meter as it looks (its fill and colour) */
    JIM_SIGNAL_SPEAKER,      /* 1 the speaker plays, 0 it is off (a cable in the output jack) */
    JIM_SIGNALS
} jim_signal;

#define JIM_SIGNAL_EFFECTS 8

typedef void (*jim_signal_effect_fn)(int32_t now, int32_t was);

/* Every signal to its starting value (0, the battery, charging and volume -1, the speaker 1), the revision 0, no effects. */
void jim_signals_init(void);
int32_t jim_signal_get(jim_signal s);
/* A new value: kept, the revision bumped, the signal's effects run (in the order registered). The same: nothing. */
void jim_signal_set(jim_signal s, int32_t value);
/* Bumped by every change: the shell draws again when it moved. */
uint32_t jim_signals_revision(void);
/* `fn` runs on each change of `s`. 0, or -1 if JIM_SIGNAL_EFFECTS are registered already. */
int jim_signal_effect(jim_signal s, jim_signal_effect_fn fn);

#endif
