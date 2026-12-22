/*
 * The core's test modules (issue #57, phase 4; the owner, 2026-12-12: "Test modules for core is
 * fine. As long as they are small and efficient."): one for each kind the core's tests need a module of, each as small
 * as its use allows, so the core is tested without any module a person would install, and no such module's sound or
 * page can fail a core test. Never bundled, never on a unit: built for the simulator (the seed
 * "tests": platform/sim) and, where a Blackfin test loads one, as a module file there (tests/CMakeLists.txt).
 *
 * Each is one source, <name>.c, and a module.json. Its id and name are TEST_ID and TEST_NAME, so the build can make a
 * second module of a kind from the same code ("tone 2", test.tone2: a list needs two to choose between).
 */
#ifndef JIM_TEST_MODULES_H
#define JIM_TEST_MODULES_H

#include "jim/module.h"

extern const jim_module jim_test_tone;   /* synth: voices by the channel's expression, a square or a saw */
extern const jim_module jim_test_hit;    /* drum: a key a pitch, the drum envelope over it */
extern const jim_module jim_test_gain;   /* effect: a gain and a mix (listed) */
extern const jim_module jim_test_octave; /* note effect: each note and one above it */
extern const jim_module jim_test_ramp;   /* modulator: a rising ramp */
extern const jim_module jim_test_tick;   /* clock: the tempo asked of the transport, a click on each beat */
extern const jim_module jim_test_trim;   /* master: a level */
extern const jim_module jim_test_feed;   /* input: the platform's input, routed and passed on */
extern const jim_module jim_test_count;  /* utility on the kit's blocks: counts detents */
extern const jim_module jim_test_card;   /* utility with its own draw() */
extern const jim_module jim_test_gallery; /* utility: the UI kit's widgets, a page each (simulator only) */
extern const jim_module jim_test_style;  /* expression page (the synth's; TEST_DRUM: the drum's) */
extern const jim_module jim_test_reel;   /* tape: four silent tracks, the live sound passed on */
extern const jim_module jim_test_desk;   /* mixer: the tracks and the live sound summed */
extern const jim_module jim_test_disc;   /* recorder: a page, the master passed on */
extern const jim_module jim_test_take;   /* synth that takes a sample: big memory the core fills, played from the start */
extern const jim_module jim_test_hand;   /* input that hands a sample over: the library's first, on an orange click */
/* four from jim/dsp's blocks alone, no DSP of their own (E475, E476): what they can't be made from is the next block */
extern const jim_module jim_test_pluck;  /* synth: a plucked string */
extern const jim_module jim_test_bar;    /* synth: a struck bar */
extern const jim_module jim_test_chorus; /* effect */
extern const jim_module jim_test_fold;   /* effect: a wave folder at twice the rate */

#endif
