/*
 * The JimOS core, as a platform drives it. The platform owns the main loop,
 * the clock and the screen's memory; the core owns what happens.
 *
 *   jim_os_start(w, h, safe, now)  once: the screen's size, and `safe`, the
 *                                part of it the user can see (jim/ui.h, the
 *                                safe area); presents the first frame
 *   jim_os_draw(&canvas)         from jim_hal_present: draws the scene into a
 *                                canvas (the whole screen, or one tile of it)
 *   jim_os_input(&event, now)    for each key or encoder event, in order
 *   jim_os_tick(now)             often (every frame at least): presents if
 *                                anything changed
 *
 * Time is in milliseconds from any origin, never going back. In the simulator
 * it is virtual, so a session is the same every run.
 *
 * What the last frame showed can be read back as data through the UI kit's
 * record (jim/ui.h: jim_ui_count, jim_ui_item_at, jim_ui_find).
 */
#ifndef JIM_OS_H
#define JIM_OS_H

#include <stdint.h>

#include "jim/module.h"
#include "jim/gfx.h"
#include "jim/input.h"

#define JIM_OS_VERSION "0.1.0"

void jim_os_start(int width, int height, jim_rect safe, uint32_t now_ms);
/* Draws the current scene, clipped to `target` (jim/gfx.h: a canvas covers part of the screen). The same pixels
 * whichever way the screen is split into canvases (tests/test_os_tiles.c). */
void jim_os_draw(const jim_canvas *target);
void jim_os_input(const jim_input *event, uint32_t now_ms);
void jim_os_tick(uint32_t now_ms);
/* The platform found that the last run crashed (E69): a page with these lines (at most JIM_OS_CRASH_LINES, each
 * cut to JIM_UI_VALUE_MAX - 1 characters) until the next input, which only closes it. */
#define JIM_OS_CRASH_LINES 4
/* The power switch moved (E74): 0 off, 1 on. Off while something still powers the unit (USB: E73), the OS goes
 * to standby: every held note released, the screen black, input ignored, no screensaver. On again, it carries on
 * where it was. */
void jim_os_power(int on, uint32_t now_ms);
/* 1 while in standby (E74, E83: the switch off, or the battery ran low): the platform may power the panel down. */
int jim_os_standby(void);
void jim_os_crash(const char *const *lines, int count);

/*
 * Sound (E48). The platform chooses the instrument and gives its state memory (state_size bytes, aligned as
 * the engine says), before jim_os_start; the core plays it from the keyboard (f3 is MIDI 53; left and right
 * shift by octaves) with the four encoders as its parameters in synth mode.
 *
 * The platform pulls audio: jim_os_audio renders `frames` (at most JIM_OS_AUDIO_MAX) stereo Q31 frames at
 * 44.1 kHz. Input reaches it through a single-producer, single-consumer queue, so jim_os_audio may run in an
 * interrupt while jim_os_input runs in the main loop.
 */
#define JIM_OS_AUDIO_MAX 512u
void jim_os_set_engine(const jim_module *engine, void *state, uint32_t state_size);
/* The slots (M4, tape.md T1): a module for each, chained synth -> tape -> out; the mode keys show the slot's screen
 * and give it the encoders, taps and the keys it asks for (synth mode: the synth slot; tape mode: the tape slot).
 * jim_os_set_engine is the synth slot. `bulk` is the big memory the module may ask for (bulk_size; SDRAM on the
 * unit), already zeroed by the platform (the unit clears it by memory DMA: E40), up to bulk_bytes, or null. A module of the wrong kind for its slot is
 * refused. */
/* JIM_SLOT_DRUM (E98): drum mode's instrument, a synth-kind module; mixed with the synth before the tape. */
typedef enum jim_slot { JIM_SLOT_SYNTH, JIM_SLOT_TAPE, JIM_SLOT_DRUM, JIM_SLOTS } jim_slot;
void jim_os_set_module(jim_slot slot, const jim_module *module, void *state, uint32_t state_size, void *bulk,
                       uint32_t bulk_bytes);
void jim_os_audio(q31 *left, q31 *right, uint32_t frames);
/* Sound in (M3.15, E80): the platform hands over the input frames that line up with the next jim_os_audio call,
 * stereo Q31, before making it, from the same context (the audio interrupt on the unit); null when it has no
 * input. Kept for that one block, read through jim_os_audio_input. While the mic key has the input on (tape.md
 * T8), the core adds it to what is heard after the synth, so the tape records it. */
void jim_os_audio_in(const q31 *left, const q31 *right, uint32_t frames);
/* The current block's input, as handed over (null pointers and 0 frames when none). Only from the audio path. */
uint32_t jim_os_audio_input(const q31 **left, const q31 **right);

/* Frames presented since start. */
uint32_t jim_os_frames(void);
/* 1 if a change waits for the next frame (the frame clock, E78), or a module has yet to handle an event (E90): the
 * screen doesn't show it yet. */
int jim_os_pending(void);

#endif
