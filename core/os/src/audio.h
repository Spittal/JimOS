/* The core's sound, inside core/os (audio.c; the slot graph, ADR 0008). */
#ifndef JIM_OS_AUDIO_H
#define JIM_OS_AUDIO_H

#include "jim/isolate.h"
#include "jim/os.h"

#include "state.h"

/* The screen's parameter values: 0..1000, sent as Q15. A detent moves 10 (the shown 0..100), a detent with the
 * encoder held down 1 (fine adjust; the shown value gains a tenth). */
#define JIM_OS_VALUE_MAX 1000
#define JIM_OS_VALUE_STEP 10

/* E358: the tape tracks heard (bit t: track t + 1), the rest faded out before the mixer reads them: a mute scene held.
 * 0xFFFF: all. Main loop. */
void jim_audio_heard_tracks(uint16_t mask);

/* 1 while the audio path runs (jim_os_audio): a service's request from there is queued, not carried out (log.c). */
int jim_audio_in_path(void);

/* Queues an event for a source (or the tape) by its jim_slot, or for any place; 0, or -1 if the queue was full (the
 * event is dropped). */
int jim_audio_send(jim_slot slot, const jim_event *event);
int jim_audio_send_to(jim_unit unit, unsigned place, const jim_event *event);
/* A source's module (null if none), by jim_slot. */
const jim_module *jim_audio_module(jim_slot slot);
/* A place's state, for its module's draw (reading) or idle (writable), from the main loop; null if empty. */
const void *jim_audio_slot_state(jim_unit unit, unsigned place);
void *jim_audio_slot_state_idle(jim_unit unit, unsigned place);
/* The values (0..JIM_OS_VALUE_MAX) the screen shows for a place's eight parameters; null if the place is empty. */
uint16_t *jim_audio_values(jim_unit unit, unsigned place);
/* How many modules the lists hold at most: every isolated module file (JIM_ISOLATED_MAX, jim/isolate.h), 16
 * privileged ones (modules.c's LOADED) and 16 a platform or a test adds itself. No kind has a smaller cap of its
 * own: a list holds what is installed, and scrolls. */
#define JIM_AUDIO_LISTED (JIM_ISOLATED_MAX + 32u)
/* The effects the user may add (jim_os_catalogue_add). */
unsigned jim_audio_catalogue(const jim_module *const **list);
/* The installed modules of one kind (the note effects, the modulators, the clocks...), all of them, in the order
 * every list of modules has (audio.c's `listed`: by the name shown, a run of digits as a number, a tie by the id);
 * how many. `*list` is the core's own, read in place: good until the set of installed modules changes (main loop). */
unsigned jim_audio_catalogue_of(uint32_t kind, const jim_module *const **list);
/* Counts the changes to the set of installed modules (one added, replaced, removed): a row kept as a number is
 * looked up again when it moves. */
uint32_t jim_audio_listed_generation(void);
/* A shown value (0..JIM_OS_VALUE_MAX) as sent: a choice's i * Q15_MAX / (n - 1) (ADR 0009), else scaled. */
q15 jim_audio_value_q15(const char *const *choices, int value);
/* ADR 0008 stage 1, the guard: when the audio path has been over budget, bypasses the newest effect still running
 * and returns it (the main loop; jim_os_tick calls it), else null. A removal gives the bypassed another go. */
const jim_module *jim_audio_guard(void);
/* Frees what removed modules held once the audio path has let go of them; the clock follows its module; modules'
 * background() (main loop; jim_os_tick calls it every pass). */
void jim_audio_collect(void);
/* Where the queue's end is now, and whether the audio path has handled every event before it: the shell redraws a
 * module's screen once its events have reached the module's state (E90). */
uint32_t jim_audio_mark(void);
int jim_audio_reached(uint32_t mark);
/* The album's main-loop pass (album.c's jim_album_step, with the recorder placed); jim_os_tick calls it. */
void jim_audio_album(void);
/* E139: whether `unit`'s new source is still having its sample read (the old one plays meanwhile): how far, 0-99, and
 * the sample's path; -1 if not. */
int jim_audio_loading(jim_unit unit, const char **sample);
/* 1 while a put is still on its way into the graph (a sample read a piece a pass, a module waiting for its role's big
 * share): what the setup reads now is not yet what was asked for (live.c's baseline, E147). */
int jim_audio_settling(void);
/* E281: whether a module hears the platform's input in its process(): an instrument whose manifest declares the
 * capability "input" (a sampler). */
int jim_audio_hears_input(const jim_module *e);
/* E283: a channel's whole expression asked for (a sound loaded): 0, or -1 (try again next pass). Main loop. */
int jim_audio_expression_all(unsigned channel, const q15 *values, unsigned count, const jim_play_shapes *shapes);
/* E292: the synth channel's curve, or its tuning, asked for (the expression service; main loop): staged for the
 * reducer and posted. The shape is one jim_curve_ok or jim_tuning_ok passed. 0, or -1 (the queue is full). */
int jim_audio_play_curve(const jim_curve *curve);
int jim_audio_play_tuning(const jim_tuning *tuning);
/* The transport's state as published, a consistent copy. Main loop. */
void jim_audio_state(jim_transport_status *out);
/* E246: the input channel's state as published (the core's own: state.h), a consistent copy. Main loop. */
void jim_audio_input(jim_input_state *out);
/* E247: the master's level measured from now on, into the output service's state (services.c: a module was given it).
 * Main loop. */
void jim_audio_meter_output(void);
/* E356: the levels service's state measured each chunk from now on (a module was given it). Main loop. */
void jim_audio_meter_levels(void);
/* An input's TAKE landed since the last call (main loop): 1 and the sample's id (the last one), or 0. */
int jim_audio_take(int32_t *id);
/* E272: the unit's motion as modules read it (the motion service's: services.c gives it by capability). */
const jim_motion *jim_audio_motion(void);
/* A SET_SAFE_AREA landed since the last call (main loop): 1 and its value (the last one), or 0. */
int jim_audio_safe_area(int32_t *value);
/* ADR 0012: an action for the reducer (JIM_ACTION_*, or state.h's host types), from the shell's keys or a service's
 * request (services.c), in the main loop or on the audio path. 0, or -1 (not one, or the queue is full). _from: with who asked (a module's `who`: the transport's changed_by; 0 the core). */
int jim_audio_request(uint8_t type, int32_t value);
int jim_audio_request_from(uint8_t type, int32_t value, uint8_t from);
/* E212: the last radio tune or seek (JIM_ACTION_HOST_RADIO_*) the reducer let through since the last call (its type
 * and value): 1, or 0 if none. Main loop. */
int jim_audio_radio_request(uint8_t *type, int32_t *value);
/* Issue #66: the last radio de-emphasis (50 or 75 microseconds) the reducer let through since the last call: 1 and it,
 * or 0. Main loop. */
int jim_audio_radio_deemphasis(uint8_t *us);
/* E278: a TIME_SET the reducer let through since the last call: 1 and its value (jim/date.h's packed time; the last
 * one), or 0. Main loop. */
int jim_audio_time_set(int32_t *value);
/* Every module installed, each once (config.installed); how many. Main loop. */
unsigned jim_audio_installed(const jim_module *const **list);
/* What a utility is given at init besides its services: the idle scratch, the sample library. Main loop. */
void jim_audio_utility_config(jim_module_config *config);
/* The shown values a fresh module's parameters start at (its `initial`s, on whole steps): a place's, and the open
 * utility's, which has no place. */
void jim_audio_starting_values(const jim_module *e, uint16_t values[JIM_PARAM_COUNT]);


/* ADR 0018 (module files, core/os/src/modules.c): why the host refuses a module (null: it doesn't); the module of an
 * id in the lists or the places; a new one added to its kind's list; `old` replaced by `now` (null: forgotten)
 * everywhere, its state kept where both read it alike (0, -2 busy: again next pass, -1). Main loop. */
const char *jim_audio_refusal(const jim_module *e);
const jim_module *jim_audio_find(const char *id);
int jim_audio_add(const jim_module *e);
int jim_audio_replace(const jim_module *old, const jim_module *now);

#endif
