/*
 * The JimOS module ABI (ADR 0007): the contract between the OS and every module, whatever its kind.
 *
 * A module is a plain C descriptor (struct jim_module) with function pointers. Modules own no memory: they declare
 * how much state they need and the host places it, in fast L1 memory where it fits. Modules never allocate, never
 * block, and never touch hardware.
 *
 * Timing contract
 *   - The host calls process() with at most `max_frames` frames.
 *   - The host delivers each event between process() calls, at the exact frame it belongs to (it splits blocks as
 *     needed). Modules see a simple sequence: event, process, event, process...
 *   - All audio is Q31 stereo at 44.1 kHz. process() overwrites its outputs.
 *   - The input may be null (the slot has none: a synth's usually). Input and output may be the same buffers (in
 *     place): read each frame before writing it.
 *
 * Kinds: a synth ignores its input; an effect transforms it; an input or a recorder reads it.
 *
 * Versioning: a module built for a different JIM_MODULE_ABI_VERSION is refused at load time, never guessed at.
 */
#ifndef JIM_MODULE_H
#define JIM_MODULE_H

#include <stdint.h>

#include "jim/dsp/fixed.h"

/* Code off the audio path: drawing, help, menus, set-up (E95). On the unit it lives in SDRAM and runs through the
 * instruction cache, keeping L1's fast memory for audio; elsewhere it changes nothing that matters. Never on
 * anything `process` calls. GCC's and Clang's `cold`: such functions go in .text.unlikely, which the unit's linker
 * script puts in SDRAM, and are compiled for size. */
#if defined(__GNUC__)
#define JIM_COLD __attribute__((cold))
#else
#define JIM_COLD
#endif

#define JIM_MODULE_ABI_VERSION 5u /* 1 was the engine ABI (jim/engine.h): render(), synths only; 2 had no idle(); 3 no
                                  * listed[]; 4 no key_help */
#define JIM_SAMPLE_RATE 44100u
/* The controls (the owner, 2026-12-01: shift layers and taps are part of the contract). Parameters 0-3 are the
 * encoders turned (blue, green, white, orange), 4-7 the same with shift held. Taps 0-3 are the encoders pressed,
 * 4-7 with shift held. */
#define JIM_ENCODERS 4u
#define JIM_PARAM_COUNT 8u
#define JIM_PARAM_SHIFT 4u /* add to an encoder's number: its shift parameter or shift tap */
#define JIM_TAP_COUNT 8u
#define JIM_HELP_LINES 4u
#define JIM_NAME_MAX 12u /* characters in a module's, parameter's or tap's name: the screen's labels */

typedef enum jim_module_kind {
    JIM_MODULE_SYNTH = 1,
    JIM_MODULE_EFFECT = 2,
    JIM_MODULE_INPUT = 3,
    JIM_MODULE_TAPE = 4, /* the tape slot: records what is heard (its input), plays into the mix (tape.md) */
} jim_module_kind;

/* The keys a module may ask for (its `keys` mask, bit 1 << key), delivered as JIM_EVENT_KEY while its mode is on
 * screen (tape.md: the tape needs the transport, the track keys, its edit keys and 1-8). The host keeps the rest. */
typedef enum jim_module_key {
    JIM_MKEY_REC, JIM_MKEY_PLAY, JIM_MKEY_STOP, JIM_MKEY_LEFT, JIM_MKEY_RIGHT,
    JIM_MKEY_T1, JIM_MKEY_T2, JIM_MKEY_T3, JIM_MKEY_T4,
    JIM_MKEY_LIFT, JIM_MKEY_DROP, JIM_MKEY_SPLIT,
    JIM_MKEY_S1, JIM_MKEY_S2, JIM_MKEY_S3, JIM_MKEY_S4, JIM_MKEY_S5, JIM_MKEY_S6, JIM_MKEY_S7, JIM_MKEY_S8,
    JIM_MKEY_MIC, JIM_MKEY_SEQ,
    JIM_MKEY_MODE, /* the key of the mode showing the module, pressed again (the tape: shift + tape, erase) */
    JIM_MKEY_COUNT
} jim_module_key;
#define JIM_MKEY_BIT(k) (1u << (k))

/* ABI 5 (E104): what one of a module's keys does, for help: shown as the key's icon and a word or two, its shift
 * variant on the same line (the T keys in a row along the bottom, as they sit below the screen). */
typedef struct jim_key_help {
    uint8_t key;         /* a jim_module_key */
    const char *text;    /* what it does; null: nothing without shift */
    const char *shifted; /* with shift held; null: nothing */
} jim_key_help;

typedef enum jim_event_type {
    JIM_EVENT_NOTE_ON = 1,
    JIM_EVENT_NOTE_OFF = 2,
    JIM_EVENT_PARAM = 3,
    JIM_EVENT_TAP = 4, /* an encoder pressed: `param` the tap, 0..JIM_TAP_COUNT-1 (4-7 with shift) */
    JIM_EVENT_TURN = 6, /* an endless parameter turned (the module's `endless` mask): `param` which, `value` the detents
                         * (signed); the host keeps no value for it (a scrub: tape.md) */
    JIM_EVENT_KEY = 5, /* a key the module asked for: `param` the jim_module_key, `velocity` 1 down 0 up, `note` 1 if
                        * shift was held */
} jim_event_type;

typedef struct jim_event {
    uint32_t frame;      /* position in the host's timeline, in frames */
    uint8_t type;        /* jim_event_type */
    uint8_t note;        /* NOTE_ON / NOTE_OFF: MIDI note number */
    uint8_t velocity;    /* NOTE_ON: 1..127 */
    uint8_t param;       /* PARAM: 0..JIM_PARAM_COUNT-1; TAP: 0..JIM_TAP_COUNT-1 */
    q15 value;           /* PARAM: 0..Q15_MAX */
} jim_event;

typedef struct jim_param_info {
    const char *name; /* at most JIM_NAME_MAX characters. Required for 0-3 (the host refuses a module without
                       * them: the owner, 2026-12-01); for 4-7 null means the control is unused */
    q15 initial;
} jim_param_info;

typedef struct jim_module_config {
    uint32_t max_frames; /* largest block process() will be asked for */
    void *bulk;          /* the big memory it asked for (bulk_size), zeroed; null if none was asked or none is free */
    uint32_t bulk_bytes; /* how much of it the host gave: possibly less than asked (a tape: a shorter tape) */
    /* E101: fast memory (L1 on the unit) the module may use only inside idle(), for its main-loop work (an FFT):
     * shared, its contents not kept from one call to the next, null if none. Big memory is slow: SDRAM on the unit,
     * where a heavy burst of the core's own accesses starves the panel's video and shifts the picture (E40, E63,
     * E101). Work there in bursts and the picture shifts; copy in, work here, copy out. */
    void *idle_scratch;
    uint32_t idle_scratch_bytes;
} jim_module_config;

struct jim_canvas; /* jim/gfx.h: only a module that draws includes it */

typedef struct jim_module {
    uint32_t abi_version;
    uint32_t kind;             /* jim_module_kind */
    const char *id;            /* reverse-DNS, stable forever: "org.jimos.sine" */
    const char *name;          /* shown on screen */
    uint32_t state_size;       /* bytes the host must provide */
    uint32_t state_align;      /* power of two */
    uint32_t bulk_size;        /* big memory it would like (SDRAM on the unit, slow; 0: none): config.bulk */
    uint32_t keys;             /* the keys it wants (JIM_MKEY_BIT mask) while its mode is on screen */
    uint32_t endless;          /* parameters that are endless (bit p): turns arrive as JIM_EVENT_TURN, no bar shown */
    /* ABI 4 (E100), ABI 5 (E104): an effect's parameters on the effects list, one per encoder but orange (which
     * scrolls every list, the owner, 2026-12-02): [0] blue, [1] green, [2] white. Each the parameter's number + 1, or 0
     * for none. The list shows each as a small bar in its encoder's colour, and that encoder turns it. Nearly always an
     * effect lists its dry/wet (the drive and the EQ list only their mix, on white); a module may list any parameter,
     * or none. */
    uint8_t listed[3];
    jim_param_info params[JIM_PARAM_COUNT]; /* 0-3 the encoders, 4-7 shift + the encoders */
    const char *taps[JIM_TAP_COUNT];        /* what pressing an encoder does (4-7: with shift), at most 12 characters;
                                             * null: nothing (no event is sent) */
    const char *help[JIM_HELP_LINES]; /* notes on anything help doesn't show from params, taps and key_help; null:
                                       * unused */
    /* ABI 5 (E104): what its keys do (those in `keys`), in the order help shows them; ends at an entry with neither
     * text; null: none. */
    const jim_key_help *key_help;

    /* state points at state_size zeroed bytes, aligned to state_align. */
    void (*init)(void *state, const jim_module_config *config);
    void (*handle_event)(void *state, const jim_event *event);
    void (*process)(void *state, const q31 *in_left, const q31 *in_right, q31 *out_left, q31 *out_right,
                    uint32_t frames);
    /* Optional (null: the core draws its standard screen from params): the module's own screen, drawn with the UI
     * kit into `canvas` (a struct jim_canvas). Called from the main loop, never the audio path; reads state only. */
    void (*draw)(const void *state, const struct jim_canvas *canvas);
    /* Optional: nonzero while its screen moves by itself (a tape rolling): the host redraws it every frame (at most 30
     * a second, the frame clock) while it is on screen. Main loop only; reads state only. */
    int (*animating)(const void *state);
    /* Optional (ABI 3, E97): the module's main-loop work for its screen (an analyser's FFT), called once before each
     * frame of its screen is drawn, with its state writable. process() may interrupt it (on the unit the audio path
     * is an interrupt), so state shared with process() is handed over the way a ring is: process() writes, idle()
     * reads behind it. Never called from the audio path; may take a while (it is main-loop time), not forever. */
    void (*idle)(void *state);
} jim_module;

#endif
