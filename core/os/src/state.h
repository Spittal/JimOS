/*
 * The core's state and its reducer (ABI 7, ADR 0012; docs/plans/core-state.md).
 *
 * jim_state_reduce is the one place the shared state changes: a pure function of the state and an action, run by the
 * audio path before each chunk over the actions posted since. What needs a division (a tempo's tick length) or the
 * hardware (the input's gain) is finished by the main loop from what the reducer recorded, which then posts back
 * (JIM_ACTION_HOST_*). A LOCATE is recorded here for the audio path to move the clock; a TAKE_SAMPLE for the main
 * loop to load (storage: never on the audio path); a SET_SAFE_AREA for the main loop to apply (the screen's); a RADIO_TUNE or _SEEK for the main loop to hand to the
 * platform (E212).
 */
#ifndef JIM_OS_STATE_H
#define JIM_OS_STATE_H

#include <stdint.h>

#include "jim/module.h"

/* Actions only the host posts (the main loop's results): never accepted from a module. */
#define JIM_ACTION_HOST_GAIN_APPLIED (JIM_ACTION_COUNT + 0) /* the input's gain the hardware gave, half dB */
/* E212: the FM receiver as the platform reports it, JIM_RADIO_PACK(freq, rssi, snr, busy) */
#define JIM_ACTION_HOST_RADIO (JIM_ACTION_COUNT + 1)
#define JIM_ACTION_HOST_COUNT (JIM_ACTION_COUNT + 2)
#define JIM_RADIO_PACK(freq, rssi, snr, busy)                                                                     \
    ((int32_t)((uint32_t)(uint16_t)(freq) | (uint32_t)(uint8_t)(rssi) << 16 | ((uint32_t)(snr) & 0x7Fu) << 24 |      \
               ((busy) ? 0x80000000u : 0u)))

#define JIM_STATE_TEMPO_MIN 4000u
#define JIM_STATE_TEMPO_MAX 30000u
#define JIM_STATE_TEMPO_START 12000u
#define JIM_STATE_RATE_ONE 65536u
#define JIM_STATE_RATE_MIN 32768u
#define JIM_STATE_RATE_MAX 131072u
#define JIM_STATE_GAIN_MIN (-48)
#define JIM_STATE_GAIN_MAX 80

/* The audio path's working state: the shared one, and what the reducer leaves for the audio path to do. */
typedef struct jim_state_work {
    jim_state state;        /* its `serial` and transport.clock are the publisher's */
    uint8_t locate;         /* a LOCATE came: move the clock to `locate_frames` (frames at rate 1) */
    uint32_t locate_frames;
    uint8_t take;           /* a TAKE_SAMPLE came: `take_id` for the main loop to load (the last one a chunk) */
    int32_t take_id;
    uint8_t safe;           /* a SET_SAFE_AREA came: `safe_value` for the main loop to apply (the last one a chunk) */
    int32_t safe_value;
    uint8_t radio;          /* E212: a RADIO_TUNE or _SEEK came (its type): `radio_value` for the main loop (the last) */
    int32_t radio_value;
} jim_state_work;

void jim_state_init(jim_state_work *w);
/* Applies one action (any type the host knows; an unknown type or a value out of range changes nothing). */
void jim_state_reduce(jim_state_work *w, const jim_action *a);

#endif
