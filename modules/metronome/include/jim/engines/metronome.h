/* The metronome (issue #43; the OP-1 guide 10, p. 32-33): the clock slot's module (JIM_MODULE_CLOCK). It
 * sets the tempo every module reads (its clock_out: BPM, beats a bar, running) and makes the click. The tempo key shows
 * its page; pressed again there, it taps the tempo. It sets the song's groove too (ADR 0014): the core keeps it, the
 * sequencers play it. It sends MIDI clock, or follows it (issue #73). */
#ifndef JIM_ENGINES_METRONOME_H
#define JIM_ENGINES_METRONOME_H

#include "jim/module.h"

enum {
    JIM_METRONOME_PARAM_TEMPO, /* blue: endless, a BPM a detent (40-300) */
    JIM_METRONOME_PARAM_METER, /* green: beats a bar, 2 to 7 (choices; 4 to start) */
    JIM_METRONOME_PARAM_GROOVE, /* white: the song's groove amount, the middle none (ADR 0014) */
    JIM_METRONOME_PARAM_LEVEL, /* orange: the click's level; all the way down, off */
    JIM_METRONOME_PARAM_FINE,  /* shift + blue: endless, 0.1 BPM a detent (the guide, 10.2) */
    JIM_METRONOME_PARAM_SYNC,  /* shift + green: MIDI clock (issue #73; the guide, 10.4-10.6): JIM_METRONOME_SYNC_* */
    JIM_METRONOME_PARAM_GROOVE_TYPE = 6, /* shift + white: which groove (jim_groove_names) */
};

/* Sync (issue #73): free (the tempo its own, nothing sent, what arrives ignored), send (MIDI clock, start, continue
 * and stop out over USB while the transport runs), follow (the transport started, stopped and moved by them, its tempo
 * steered by the clock). */
enum { JIM_METRONOME_SYNC_FREE, JIM_METRONOME_SYNC_SEND, JIM_METRONOME_SYNC_FOLLOW, JIM_METRONOME_SYNCS };

/* Taps (an encoder pressed): orange turns the click off and on again, its level kept (the owner, 2026-12-07). */
enum { JIM_METRONOME_TAP_CLICK = 3 };

#define JIM_METRONOME_TAPS 4u            /* intervals averaged */
#define JIM_METRONOME_TAP_GAP 88200u     /* frames: a longer gap between taps starts again (2 s) */
#define JIM_METRONOME_SYNC_BEATS 4u      /* follow: the tempo is the last beats' (24 clocks each) average */
#define JIM_METRONOME_SYNC_GAP 22050u    /* follow: frames without a clock (0.5 s): the clock is gone, measure again */

extern const jim_module jim_engine_metronome;

#endif
