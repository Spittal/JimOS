/*
 * The core's state and its reducer (ADR 0012; issue #56). Private to the core since E257: modules read
 * the services' states and ask through their tables (ADR 0020; services.c), which post the actions here.
 *
 * jim_state_reduce is the one place the shared state changes: a pure function of the state and an action, run by the
 * audio path before each chunk over the actions posted since. What needs a division (a tempo's tick length) or the
 * hardware (the input's gain) is finished by the main loop from what the reducer recorded, which then posts back
 * (JIM_ACTION_HOST_*). A LOCATE is recorded here for the audio path to move the clock; an input's TAKE for the main
 * loop to load (storage: never on the audio path); a SET_SAFE_AREA for the main loop to apply (the screen's); a radio
 * service's tune or seek for the main loop to hand to the platform (E212, E243), and the same for the time-set
 * service's time (E278).
 */
#ifndef JIM_OS_STATE_H
#define JIM_OS_STATE_H

#include <stdint.h>

#include "jim/date.h" /* a time the clock may be set to */
#include "jim/dsp/voice.h" /* the expression's shapes: jim_curve, jim_tuning */
#include "jim/hal.h" /* the band of the radio */
#include "jim/module.h"

/* What may be asked of the state. `value` per type, the reducer's answer in ADR 0012. The first ten are the transport
 * service's requests and the screen-set service's (E257, E258; they were the module ABI's, posted with config.post),
 * and the shell's own for the keys. */
typedef enum jim_action_type {
    JIM_ACTION_SET_TEMPO = 1,  /* BPM x100: the tempo; the rate back to 1 */
    JIM_ACTION_SET_METER = 2,  /* beats a bar, 1-16 */
    JIM_ACTION_SET_RATE = 3,   /* Q16, 32768-131072: the playback rate */
    JIM_ACTION_START = 4,      /* running */
    JIM_ACTION_STOP = 5,       /* not running, not recording */
    JIM_ACTION_ARM = 6,        /* 0 or 1: rec held */
    JIM_ACTION_RECORD = 7,     /* 0 or 1: recording (the tape's say; the host's for rec held + a key: record now) */
    JIM_ACTION_LOCATE = 8,     /* frames at rate 1 from the song's start: the tick there, on the next chunk */
    /* The song's groove (ADR 0014): JIM_GROOVE_ACTION(type, amount), the type a JIM_GROOVE_*, the amount -100..100 (0
     * none). An unknown type changes nothing. */
    JIM_ACTION_SET_GROOVE = 9,
    /* The screen's safe area, the part the bezel doesn't hide (jim_ui_safe; the safe-area finder measures it):
     * JIM_SAFE_AREA_ACTION(left, top, right, bottom), each the pixels hidden on that side, 0-255. The host applies it
     * in the main loop and logs it; one that leaves too little visible is refused. Until the next start. */
    JIM_ACTION_SET_SAFE_AREA = 10,
    JIM_ACTION_COUNT
} jim_action_type;

#define JIM_GROOVE_ACTION(type, amount) ((int32_t)(((uint32_t)(type) << 8) | (uint8_t)(int8_t)(amount)))
#define JIM_SAFE_AREA_ACTION(left, top, right, bottom)                                                             \
    ((int32_t)((uint32_t)(uint8_t)(left) | ((uint32_t)(uint8_t)(top) << 8) | ((uint32_t)(uint8_t)(right) << 16) |      \
               ((uint32_t)(uint8_t)(bottom) << 24)))

typedef struct jim_action {
    uint8_t type; /* jim_action_type, or a JIM_ACTION_HOST_* */
    uint8_t from; /* who asked (the transport's changed_by): 0 the core, else a module's `who` (services.c) */
    uint16_t pad;
    int32_t value;
} jim_action;

/* Actions only the core posts (the main loop's results): no service asks them. */
#define JIM_ACTION_HOST_GAIN_APPLIED (JIM_ACTION_COUNT + 0) /* the input's gain the hardware gave, half dB */
/* The other services' requests (ADR 0020; services.c): what a module asks through a service's table, carried here as
 * an action so the reducer stays the one place that decides.
 * The radio's (E212, E243): tune to a frequency in 10 kHz (JIM_RADIO_FREQ_MIN..MAX, refused outside), or seek the next
 * station up (+1) or down (-1; anything else refused). Neither changes the state: the main loop hands it to the
 * platform, and the radio service's state follows what the receiver reports. */
#define JIM_ACTION_HOST_RADIO_TUNE (JIM_ACTION_COUNT + 1)
#define JIM_ACTION_HOST_RADIO_SEEK (JIM_ACTION_COUNT + 2)
/* The input's (E246; the input service's requests, and the core's own): the inputs list's row in use (0-255; the core's
 * alone), the platform's input heard (a JIM_ROUTE_*, refused outside them; the main loop switches it), the gain asked
 * (half dB, kept within JIM_STATE_GAIN_MIN..MAX), monitoring (0 or 1), and a sample's id (not negative) for the main
 * loop to load into the instrument on screen. */
#define JIM_ACTION_HOST_INPUT_SOURCE (JIM_ACTION_COUNT + 3)
#define JIM_ACTION_HOST_INPUT_ROUTE (JIM_ACTION_COUNT + 4)
#define JIM_ACTION_HOST_INPUT_GAIN (JIM_ACTION_COUNT + 5)
#define JIM_ACTION_HOST_INPUT_MONITOR (JIM_ACTION_COUNT + 6)
#define JIM_ACTION_HOST_INPUT_TAKE (JIM_ACTION_COUNT + 7)
/* The time-set service's (E278), and the core's own for `jimos clock set`: the real-time clock set to a date and a time
 * of day, jim/date.h's jim_date_pack (a real date, 2011-01-01 to 2099-09-18; anything else refused). It changes no
 * state: the main loop hands it to the platform, and the time service's state follows what the clock then reads. */
#define JIM_ACTION_HOST_TIME_SET (JIM_ACTION_COUNT + 8)
/* The expression's (E283; the expression service's request, and the core's own): one setting of a channel's,
 * JIM_EXPRESSION_ACTION(channel, setting, value): refused for a channel or a setting there isn't, the value kept
 * within 0..Q15_MAX. And the core's alone (a sound loaded): a channel's whole row at once, taken from
 * jim_state_work's `style_staged` (the value: the channel). */
#define JIM_ACTION_HOST_EXPRESSION (JIM_ACTION_COUNT + 9)
#define JIM_ACTION_HOST_EXPRESSION_ALL (JIM_ACTION_COUNT + 10)
/* E292: the synth channel's shapes, the core's alone to post (the expression service's set_curve and set_tuning
 * stage the shape and post these; a sound loaded brings its shapes with its row, _ALL): the envelope's curve, or the
 * tuning, taken from jim_state_work's `shapes_staged[JIM_SHAPES_ASKED]` if it is valid (jim_curve_ok, jim_tuning_ok),
 * else nothing changes. The value isn't used. */
#define JIM_ACTION_HOST_PLAY_CURVE (JIM_ACTION_COUNT + 11)
#define JIM_ACTION_HOST_PLAY_TUNING (JIM_ACTION_COUNT + 12)
/* E313: the midi service's request: one message out over USB MIDI, JIM_MIDI_ACTION(status, data1, data2), the
 * bytes as the wire has them. Refused unless it is one a module may send (jim_state_midi_ok). It changes no state: it
 * joins jim_state_work's `midi_out` (dropped and counted there when that is full), which the main loop hands to the
 * platform. */
#define JIM_ACTION_HOST_MIDI_SEND (JIM_ACTION_COUNT + 13)
/* The radio's de-emphasis (issue #66): 50 or 75 microseconds, anything else refused. The radio service's state takes it
 * when the main loop hands it to the platform, and the core keeps it across restarts (live.c). */
#define JIM_ACTION_HOST_RADIO_DEEMPHASIS (JIM_ACTION_COUNT + 14)
#define JIM_ACTION_HOST_COUNT (JIM_ACTION_COUNT + 15)
#define JIM_MIDI_ACTION(status, data1, data2)                                                                      \
    ((int32_t)((uint32_t)(uint8_t)(status) | ((uint32_t)(uint8_t)(data1) << 8) | ((uint32_t)(uint8_t)(data2) << 16)))
/* Whether `word` (a JIM_MIDI_ACTION) is a message a module may send: a channel message (8n to En) with data bytes
 * under 128, a program change's and a channel pressure's second byte 0, a note on's velocity not 0; or the clock,
 * start, continue or stop, alone. */
int jim_state_midi_ok(uint32_t word);
/* The messages waiting to go out: the reducer (the audio path) writes, the main loop reads. */
typedef struct jim_midi_out {
    volatile uint32_t head; /* written: the audio path's */
    volatile uint32_t tail; /* read: the main loop's */
    volatile uint32_t dropped; /* found it full: the audio path's */
    uint32_t word[JIM_MIDI_OUT];
} jim_midi_out;
#define JIM_EXPRESSION_ACTION(channel, setting, value)                                                             \
    ((int32_t)(((uint32_t)(channel) << 24) | ((uint32_t)(setting) << 16) | ((uint32_t)(value) & 0xFFFFu)))
#define JIM_EXPRESSION_CHANNELS 2u /* 0 the synth channel's, 1 the drum channel's */
/* E292: the synth channel's shapes beside its row (jim/module.h, "the expression"): the envelope's curve and the
 * tuning. Staged in two places: a module's request, and a sound's (with its row). */
typedef struct jim_play_shapes {
    jim_curve curve;
    jim_tuning tuning;
} jim_play_shapes;
enum { JIM_SHAPES_ASKED, JIM_SHAPES_SOUND, JIM_SHAPES_STAGED };
#define JIM_STYLE_CHANGED_SHAPES 0x80u /* in `style_changed`: the synth channel's curve or tuning */

#define JIM_STATE_TEMPO_MIN 4000u
#define JIM_STATE_TEMPO_MAX 30000u
#define JIM_STATE_TEMPO_START 12000u
#define JIM_STATE_RATE_ONE 65536u
#define JIM_STATE_RATE_MIN 32768u
#define JIM_STATE_RATE_MAX 131072u
#define JIM_STATE_GAIN_MIN (-48)
#define JIM_STATE_GAIN_MAX 80

/* The input channel's, the core's own (E246: modules read the input service's state, which the audio path publishes
 * from this): where it comes from, whether it is heard, its gain. `source` is the input module's row in the inputs
 * list (the catalogue's input modules in order). */
typedef struct jim_input_state {
    uint8_t source;       /* the inputs list's row: the input module in use */
    uint8_t monitor;      /* the mic key: heard (and so recorded) */
    int16_t gain_half_db; /* asked for: -48 to +80 (-24 to +40 dB) */
    int16_t gain_applied; /* what the hardware gave, half dB (the main loop fills it in) */
    uint8_t route;        /* JIM_ROUTE_*, the platform's input heard */
} jim_input_state;

/* The audio path's working state: the shared one, and what the reducer leaves for the audio path to do. */
typedef struct jim_state_work {
    jim_transport_status state; /* the transport as the reducer has it; its `serial` and clock are the publisher's */
    jim_input_state input;  /* the core's own */
    uint8_t locate;         /* a LOCATE came: move the clock to `locate_frames` (frames at rate 1) */
    uint32_t locate_frames;
    uint8_t take;           /* an input's TAKE came: `take_id` for the main loop to load (the last one a chunk) */
    int32_t take_id;
    uint8_t safe;           /* a SET_SAFE_AREA came: `safe_value` for the main loop to apply (the last one a chunk) */
    int32_t safe_value;
    uint8_t radio;          /* E212: a radio tune or seek came (its type): `radio_value` for the main loop (the last) */
    int32_t radio_value;
    uint8_t clock;          /* E278: a TIME_SET came: `clock_value` for the main loop to hand to the platform (the last) */
    int32_t clock_value;
    uint8_t deemphasis;     /* issue #66: a radio de-emphasis came (50 or 75): for the main loop (the last); 0 none */
    /* E283: each channel's expression, the core's (jim/module.h's jim_expression_status says what the settings are);
     * `style_changed`: bit `channel` when one of its settings changed, for the publisher. `style_staged`: where the
     * main loop leaves a whole row before it posts JIM_ACTION_HOST_EXPRESSION_ALL (the caller's; may be null). */
    q15 style[JIM_EXPRESSION_CHANNELS][JIM_EXPRESSION_MAX];
    uint8_t style_changed;
    const volatile q15 (*style_staged)[JIM_EXPRESSION_MAX];
    /* E292: the synth channel's curve and tuning: the state's (the caller's memory, big and read only when it
     * changes, so not in fast memory; null: none kept), and where the main loop stages one (JIM_SHAPES_STAGED of
     * them; may be null). */
    jim_play_shapes *shapes;
    const jim_play_shapes *shapes_staged;
    jim_midi_out *midi_out; /* E313: where a MIDI_SEND goes (the caller's memory; null: nowhere) */
} jim_state_work;

/* How many settings a channel's expression has, and each one's value at start (as the pages' grid of 101 has the
 * instruments' defaults: n * Q15_MAX / 100, rounded down). */
unsigned jim_state_style_count(unsigned channel);
q15 jim_state_style_initial(unsigned channel, unsigned setting);
/* E292: the shapes at start: the classic curve at the row's four starting values, equal temperament. */
void jim_state_shapes_initial(jim_play_shapes *shapes);

void jim_state_init(jim_state_work *w);
/* Applies one action (any type the host knows; an unknown type or a value out of range changes nothing). */
void jim_state_reduce(jim_state_work *w, const jim_action *a);

#endif
