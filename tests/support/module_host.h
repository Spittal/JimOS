/*
 * The module host: the core around a module, for a test that needs more than its module's own functions. The real
 * core (core/os, the one the unit and the simulator run) in the test's process, with no hardware behind it: the
 * test's module is added as an installed one is, put where its kind belongs, and played as an owner plays it (keys,
 * encoders, notes); the test reads what the core's output holds, what the transport says and what the page shows.
 * Everything a module is given comes from the core itself (its services, its clock, its events, its memory), so a
 * test here asks no private header of the core and links no core library by name: the library jim_module_host
 * (the SDK's test support; in a JimOS tree `jim_module_test(... LIBS jim_engine_<dir> jim_module_host)`).
 *
 *     #include "jim/manifest.h"          // JIM_MANIFEST_<FOLDER>: what its module.json declares (the build writes it)
 *     #include "support/module_host.h"
 *
 *     jim_host_start();                                        // the core as it starts, nothing installed
 *     jim_host_add(&jim_engine_hum, JIM_MANIFEST_HUM);         // installed
 *     jim_host_put(&jim_engine_hum, 0);                        // where a synth goes, at its initial values
 *     jim_host_note(60, 100);
 *     jim_host_run(left, right, 4410, 64);                     // 100 ms of the core's output, in blocks of 64
 *     jim_host_press("synth");
 *     CHECK(jim_host_ui("bar.crumbs") != 0);                   // its page, as `expect ui` reads it
 *
 * One core a program: jim_host_start again returns it to its start (every place the host filled emptied, the
 * transport stopped at 120 BPM in 4/4 at the song's start, no groove, the synth's page shown), so each case begins
 * alike. Time only passes
 * in jim_host_run: what a call asks for (a key, a note, an event, a put) reaches the module at the next block's
 * start, as on the unit, and the main loop's pass (its idle(), the tempo followed, the page's state) runs after each
 * block. A script whose events sit on multiples of 448 frames gives the same audio at blocks of 1, 7, 32 and 64.
 *
 * Builds for the host and for the Blackfin simulator (the same source both ways, as every test); jim_host_install
 * is the host's alone.
 */
#ifndef JIM_TEST_MODULE_HOST_H
#define JIM_TEST_MODULE_HOST_H

#include <stdint.h>

#include "jim/module.h"

/* ---- the core around a module ---- */

/* The core at its start (see above). Before anything else here, and again before each case that wants a clean one. */
void jim_host_start(void);

/* A module linked into the test, installed: `declares` is what its module.json declares (JIM_MANIFEST_<FOLDER> from
 * "jim/manifest.h"), and it gets those capabilities and no other, as its file would on the unit. Once a module (again
 * is harmless); up to eight. 0, or -1 (printed, with the core's own
 * reason). */
int jim_host_add(const jim_module *m, uint32_t declares);

/* Another module the test needs beside its own (a mixer's test wants a multitrack), by id: a test module
 * ("test.reel.noise": the files a session loads as build:jmod/test/ID.jmod), so no other author's module can fail
 * the test; any other id is one of the installed set. From the folder the environment's JIMOS_HOST_MODULES names (the
 * SDK's host/sim/jmod; `jimos module test` sets it, in a checkout or the SDK). Loaded as the simulator loads a file,
 * with its own manifest's capabilities. The module, or null (no such file, or not on the host: the Blackfin simulator
 * has no files). */
const jim_module *jim_host_install(const char *id);

/* `m` put afresh where its kind belongs: a synth, a drum or an input as its channel's source; an effect as the synth
 * channel's insert; a note effect, a modulator (routed to the source's first parameter) or an expression page on the
 * synth channel (a drum's on the drum's); a master, tape, mixer, recorder or clock at its place. `values`: its
 * parameters as the core sends them (q15; -1: its initial one), or null: all initial. 0, or -1 (refused; a utility
 * has no place: it is installed and its page is reached with the keys). */
int jim_host_put(const jim_module *m, const int16_t *values);

/* `m`'s place emptied (a source stays: a channel always has one). 0, or -1. */
int jim_host_remove(const jim_module *m);

/* An event for `m` where it was put, delivered at the next block's start (its `frame` is not read): a parameter's
 * value exactly (JIM_EVENT_PARAM), a turn, a tap, a key the module asks for. */
void jim_host_event(const jim_module *m, const jim_event *event);

/* The unit's keys and encoders, by the names jim/input.h and the simulator's sessions use ("synth", "play", "t1",
 * "shift", "c4", "enc1"): the shell decides what each does, as on the unit. An unknown name fails the test. */
void jim_host_key(const char *name, int down);
void jim_host_press(const char *name); /* down, four blocks, up */
void jim_host_turn(const char *encoder, int detents);

/* A note as MIDI brings one (the keyboard's path), to the instrument chosen last (the synth's, until "drum" is
 * pressed). velocity 0: the note's end. */
void jim_host_note(uint8_t note, uint8_t velocity);

/* Any MIDI message from outside, as USB MIDI brings it (its status and two data bytes, 0 for those it hasn't): what
 * the midi service's readers see, taken before the next block. And what goes out (the keyboard's notes, then what
 * modules asked to send), oldest first: 1 and its three bytes, or 0 when nothing waits. Issue #73. */
void jim_host_midi(uint8_t status, uint8_t data1, uint8_t data2);
int jim_host_midi_out(uint8_t message[3]);

/* The platform's input from the next block on: `frames` of it (the buffers stay the test's), then silence. Null:
 * silence now. */
void jim_host_input(const q31 *left, const q31 *right, uint32_t frames);

/* `frames` of the core's output (what the unit's jack would carry), rendered in blocks of `block` (1..512), the main
 * loop's pass after each. left and right: `frames` each, or null to listen to nothing. */
void jim_host_run(q31 *left, q31 *right, uint32_t frames, uint32_t block);

/* The song moved to `frames` from its start (as recorded: at the tempo's own rate), as a tape's head moves it: the
 * clock's ticks are there at the next block's first frame, so a beat then falls where the test expects it (at 120
 * BPM, beat n of the song on frame n x 22050). */
void jim_host_locate(uint32_t frames);

/* The transport as every module reads it (the transport service's state): the tempo, the meter, running, the groove,
 * the clock's ticks. The core's, read only. */
const jim_transport_status *jim_host_transport(void);

/* The screen drawn now (320 x 160, the whole of it safe), then the record of that name as `expect ui NAME` reads it:
 * its value, or null if nothing of that name was drawn. The text is the UI kit's: good until the next call. */
const char *jim_host_ui(const char *name);

/* ---- the core's clock alone ----
 * For a test that calls its module itself and only wants the clock the core would give it (support/note_runner.h):
 * the core's tick counter, started, published before each chunk of at most 64 frames, moved on after it. One a
 * program; it is not the clock of the core above. */
void jim_host_clock_start(uint16_t bpm_x100, uint8_t beats_per_bar);
void jim_host_clock_tempo(uint16_t bpm_x100); /* taken at the next publish */
const jim_clock *jim_host_clock_publish(void);
void jim_host_clock_advance(uint32_t frames);

/* ---- the core's transport alone ----
 * For a test that calls its module itself (as the clock alone, above) and wants its transport requests carried out
 * as the core carries them out: a transport service for the module's config whose every request is checked as the
 * core's table checks it and decided by the core's own reducer at once (a tempo asked puts the rate back to 1, a
 * rate is kept within its range, stop ends recording), the state following. The clock's ticks stay the test's: no
 * time passes here, and a LOCATE moves nothing (the test puts the ticks where the core would, with
 * jim_host_transport_clock). One a program; it is not the transport of the core above.
 *
 *     const jim_module_config config = { .max_frames = 64, .transport = jim_host_transport_alone(&clock) };
 *     jim_engine_hum.init(state, &config);
 *     ... its events, its process() ...
 *     CHECK_EQ_I(jim_host_asked(JIM_HOST_ASK_START, 0), 1);             // it asked the transport to run, once
 *     jim_transport_tempo(jim_host_transport_other(), 9000);            // someone else sets a tempo
 *     CHECK_EQ_I(jim_host_transport_alone_state()->rate_q16, 65536);
 */

/* The requests of jim/module.h's transport service, in its table's order. */
typedef enum jim_host_ask {
    JIM_HOST_ASK_TEMPO,  /* set_tempo: BPM x100 */
    JIM_HOST_ASK_METER,  /* set_meter: beats a bar */
    JIM_HOST_ASK_RATE,   /* set_rate: Q16 */
    JIM_HOST_ASK_START,  /* start */
    JIM_HOST_ASK_STOP,   /* stop */
    JIM_HOST_ASK_ARM,    /* arm: 0 or 1 */
    JIM_HOST_ASK_RECORD, /* record: 0 or 1 */
    JIM_HOST_ASK_LOCATE, /* locate: frames from the song's start */
    JIM_HOST_ASK_GROOVE, /* set_groove: the type x 256 + the amount's low byte */
    JIM_HOST_ASKS
} jim_host_ask;

/* The transport at the core's start with `clock` as the clock heard (its ticks, their length, its bpm_x100 the tempo,
 * its beats a bar; null: 120 BPM in 4/4, no ticks), stopped, nothing asked yet. The table for the module under
 * test's config: what it asks is carried out and counted (jim_host_asked). */
const jim_transport_service *jim_host_transport_alone(const jim_clock *clock);

/* The same transport for someone else's requests: the core's own `who` (0), as the shell asks for a key (play: start;
 * rec held and a note: record) or another module would. Carried out the same way, not counted. */
const jim_transport_service *jim_host_transport_other(void);

/* Its state, as the module reads it. */
const jim_transport_status *jim_host_transport_alone_state(void);

/* The clock's ticks, the test's to move: where the song is and how long a tick is heard (Q16 frames; with a rate of
 * 2, half the tempo's). The core does this before each chunk. */
void jim_host_transport_clock(uint32_t tick, uint32_t tick_fraction, uint32_t frames_per_tick_q16);

/* How many requests of this kind the module under test has made (taken ones: a refused request is not counted)
 * since jim_host_transport_alone or jim_host_asked_forget; the last one's value in *last (untouched with none; null:
 * not wanted). */
unsigned jim_host_asked(jim_host_ask what, int32_t *last);
void jim_host_asked_forget(void);

#endif
