/*
 * The T2 voice page (ADR 0009, docs/plans/m5-voice.md; the Voice lane's file): the voice bank of a JIM_FLAG_VOICE
 * synth, as the OP-1 guide's envelope and play mode screens (v2.2 p. 9): attack, decay, sustain, release on the four
 * encoders, and with shift held play mode, glide, unison and bend range.
 *
 * The host keeps the bank's eight values per sound and owns the input (os.c, audio.c: the Platform lane's hooks).
 * This file says what the values are and draws them:
 *   - jim_voice_bank: the eight controls as a module declares its own (names, initial values, choices), so the host
 *     turns, stores and sends them with the machinery it has for a module's parameters (JIM_EVENT_VOICE instead of
 *     JIM_EVENT_PARAM; play mode a choice of four, one a detent);
 *   - jim_voice_page_draw: the page, from the eight values (Q15, as sent);
 *   - jim_voice_page_hints: help for the page.
 * Everything here is off the audio path (JIM_COLD).
 */
#ifndef JIM_OS_VOICE_PAGE_H
#define JIM_OS_VOICE_PAGE_H

#include "jim/dsp/fixed.h"
#include "jim/dsp/voice.h"
#include "jim/gfx.h"
#include "jim/module.h"
#include "jim/ui.h"

typedef struct jim_voice_bank_info {
    jim_param_info params[JIM_PARAM_COUNT];         /* 0-3 the encoders, 4-7 with shift: jim_voice_setting order */
    const char *const *choices[JIM_PARAM_COUNT];    /* as a module's `choices`: play mode's four; null: continuous */
} jim_voice_bank_info;

extern const jim_voice_bank_info jim_voice_bank;

/* A setting's value as the page shows it: "4.8 ms", "2.3 s", "70%", "mono", "off", "15 cents", "2 st". */
void jim_voice_page_format(unsigned setting, q15 value, char *out, int max);

/* The page into `c`: the envelope's curve and the four values, or with `shift` the play mode layer. Records
 * "voice.<name>" for each of the four values shown (the setting's name, "voice.attack": "4.8 ms") and "voice.layer"
 * ("envelope" or "play mode"). */
void jim_voice_page_draw(const jim_canvas *c, const q15 values[JIM_VOICE_SETTINGS], int shift);

/* Help for the page: the encoders (each with its shift setting), then shift + left and right for bend. Returns the
 * number of hints written, at most `max`. */
int jim_voice_page_hints(jim_ui_hint *hints, int max);

#endif
