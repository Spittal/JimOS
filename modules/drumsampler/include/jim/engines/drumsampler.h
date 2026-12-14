/*
 * The drum sampler (M5, docs/further-reading/plans/m5-sampler.md; the OP-1 guide v2.2's drum sampler, pp. 13-14 and 46): one mono
 * recording, up to 24 s, and each of the 24 drum keys plays its own part of it, with its own pitch, direction, play
 * mode and level. A new recording is cut into 24 equal parts. "Cut at hits" (shift + orange click) opens the cut page
 * (E162): orange sets the sensitivity (1-9; 5, the default, is +6 dB in under 12 ms over -18 dB of the loudest), the
 * whole recording shows where the slices would start, a key plays the slice it would get; an orange click applies
 * them to the 24 keys, a blue click (or shift + orange click, or the mic key) leaves the kit as it was. The encoders
 * edit the key played last; while an in or out point is turned the waveform zooms on it (the part filling 70% of the
 * width; shift's fine turn: max(part / 16, 10 ms) around the point), easing back to the whole 1.5 s after. Sampling as the sampler's: the mic key or an orange click opens the
 * sampling page, a key held records; with an input module as the input (the library), the host shows its page and
 * the sample it gives is loaded here whole, cut into 24 (the owner, 2026-12-05).
 */
#ifndef JIM_ENGINES_DRUMSAMPLER_H
#define JIM_ENGINES_DRUMSAMPLER_H

#include <stdint.h>

#include "jim/module.h"

#define JIM_DRUMSAMPLER_SECONDS 24u
#define JIM_DRUMSAMPLER_CAPACITY (JIM_DRUMSAMPLER_SECONDS * JIM_SAMPLE_RATE) /* frames */
#define JIM_DRUMSAMPLER_KEYS 24u
#define JIM_DRUMSAMPLER_NOTE_BASE 36u /* note 36 is key 0 (the shell's drum mode); others: note mod 24 */

/* A key's controls (all endless: they edit the key played last). On the sampling page white is the threshold and
 * orange the gain. The guide's layout (p.14). */
enum {
    JIM_DRUMSAMPLER_PITCH,     /* blue: semitones, -12..+12 */
    JIM_DRUMSAMPLER_IN,        /* green: the part's in point, 1/256 of the recording a detent */
    JIM_DRUMSAMPLER_OUT,       /* white: its out point */
    JIM_DRUMSAMPLER_MODE,      /* orange: to the end, gate (stops when let go), loop (while held) */
    JIM_DRUMSAMPLER_DIRECTION, /* shift + blue: forwards, backwards */
    JIM_DRUMSAMPLER_IN_FINE,   /* shift + green: 1/8192 a detent */
    JIM_DRUMSAMPLER_OUT_FINE,  /* shift + white */
    JIM_DRUMSAMPLER_LEVEL,     /* shift + orange: 0..100%, 2% a detent */
};
#define JIM_DRUMSAMPLER_THRESHOLD JIM_DRUMSAMPLER_OUT
#define JIM_DRUMSAMPLER_GAIN JIM_DRUMSAMPLER_MODE
#define JIM_DRUMSAMPLER_SENSITIVITY JIM_DRUMSAMPLER_MODE /* the cut page's orange: 1-9 */

enum { JIM_DRUMSAMPLER_TO_END, JIM_DRUMSAMPLER_GATE, JIM_DRUMSAMPLER_LOOP };
enum { JIM_DRUMSAMPLER_PAGE_KIT, JIM_DRUMSAMPLER_PAGE_SAMPLING, JIM_DRUMSAMPLER_PAGE_CUT };

typedef struct jim_drumsampler_part {
    int32_t start, end; /* frames of the recording */
    int8_t pitch;       /* semitones */
    uint8_t reverse, mode, level; /* level: percent */
} jim_drumsampler_part;

extern const jim_module jim_engine_drumsampler;

/* For tests and tools (main loop). */
uint32_t jim_drumsampler_length(const void *state);
unsigned jim_drumsampler_page(const void *state);
unsigned jim_drumsampler_recording(const void *state);
unsigned jim_drumsampler_current_key(const void *state);
unsigned jim_drumsampler_voices_sounding(const void *state);
jim_drumsampler_part jim_drumsampler_part_of(const void *state, unsigned key);
unsigned jim_drumsampler_sensitivity(const void *state);
unsigned jim_drumsampler_hits(const void *state); /* the cut page's slices (idle()), 0 while working them out */
void jim_drumsampler_view(const void *state, int32_t *start, int32_t *end); /* the waveform's view, frames (idle()) */

#endif
