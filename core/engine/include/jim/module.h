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
 * Types (a module's kind; ADR 0020, section 3: one type a module, never a list): a synth and a drum are instruments,
 * the synth channel's and the drum channel's (they ignore their input unless they declare the capability "input": a
 * sampler); an effect transforms its input; an input gives the input channel its sound (the platform's input it asked
 * for with the input service, passed through, or its own); a recorder reads it; a note effect makes notes; a modulator
 * makes an offset; a mixer mixes the multitrack's tracks; a clock keeps the tempo (ADR 0009); a utility is a page about
 * the unit itself, in settings, with no audio; an expression is the page that shows and changes a channel's expression
 * (below). What else the core must know before it calls a module is in its module.json (docs/modules.md, "The
 * manifest by type"), never in the descriptor: there are no flags.
 *
 * Versioning (ADR 0007, "Until 1.0.0"): a module must be built for the JimOS it runs on. One whose
 * JIM_MODULE_ABI_VERSION differs from the core's is refused at load time with the reason, never guessed at; a module
 * file calling a name the core doesn't export is refused too. Until JimOS 1.0.0 the number stays 1 and the contract
 * may change under it: rebuild every module with the OS.
 *
 * Shared state (ADR 0012, ADR 0020; docs/architecture.md, principles 6 and 8): everything a module uses from the OS is
 * a service, a small table in its config (the transport, the input, the screen...), given only to a module declaring
 * its capability in module.json. Each has a state the module reads and nobody writes but the core, and requests: a
 * module that wants something changed asks, and the core's reducer decides before the next chunk, the last request
 * winning. Props down, events up: a module decides from the state and its own input (its keys), then asks.
 */
#ifndef JIM_MODULE_H
#define JIM_MODULE_H

#include <stdint.h>

#include "jim/dsp/fixed.h"
#include "jim/dsp/groove.h"

/* Code off the audio path: drawing, help, menus, set-up (E95). On the unit it lives in SDRAM and runs through the
 * instruction cache, keeping L1's fast memory for audio; elsewhere it changes nothing that matters. Never on
 * anything `process` calls. GCC's and Clang's `cold`: such functions go in .text.unlikely, which the unit's linker
 * script puts in SDRAM, and are compiled for size. */
#if defined(__GNUC__)
#define JIM_COLD __attribute__((cold))
#else
#define JIM_COLD
#endif

#define JIM_MODULE_ABI_VERSION 1u /* 1 until JimOS 1.0.0, when versioning starts (ADR 0007) */
#define JIM_SAMPLE_RATE 44100u
/* The controls (shift layers and taps are part of the contract). Parameters 0-3 are the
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
    /* The multitrack slot: records what is heard (its input), plays into the mix (tape.md). It writes the tracks (the
     * tracks service, capability "tracks"). It and the mixer hold the song's setup, kept across restarts: they are too
     * big, or too much the song's, to be put again, so their load() may be given their live state, by the host from
     * the audio path between process() calls. Their load must then be short: plain fields, no allocation (E285). */
    JIM_MODULE_MULTITRACK = 4,
    JIM_MODULE_NOTE = 5,      /* takes notes, gives notes (`notes`, which it must have); no audio: process() is never
                               * called and may be null (a sequencer, an arpeggiator) */
    JIM_MODULE_MODULATOR = 6, /* gives an offset the host routes to a parameter (`modulate`, which it must have; an
                               * LFO); no audio: process() is never called and may be null */
    JIM_MODULE_MIXER = 7,     /* mixes the multitrack's tracks (the tracks service) and the live sound; its load()
                               * as the multitrack's (above) */
    JIM_MODULE_RECORDER = 8,  /* records the master after the master module and its effects (one recording) */
    JIM_MODULE_CLOCK = 9,     /* the tempo page and the click (it asks the tempo: the transport service) */
    /* ADR 0015: a page about the unit itself, not the sound (the safe-area finder, the stack of what is installed),
     * listed in settings under "utilities". No audio: process() is never
     * called and may be null. Its page is a page like any module's: its parameters, taps, keys and help work as
     * everywhere (a named parameter has a value the host keeps and sends as JIM_EVENT_PARAM; one also in `endless`
     * gets its turns as JIM_EVENT_TURN). What differs comes from its having no place in the graph: its state is given
     * fresh (zeroed, init) each time its page opens and is gone when it closes; every callback runs in the main loop;
     * a blue click goes back to the utilities list (the host's); JIM_EVENT_SHOWN 1 when it opens, 0 when it closes;
     * and one with its own draw() has the whole screen, the bottom bar's rows too (E281: it draws a bar itself if it
     * wants one, jim_ui_bar). Its time is the frame's (jim_ui_time). */
    JIM_MODULE_UTILITY = 10,
    /* A drum instrument: the drum channel's source (the keyboard's 24 keys are its notes 36 to 59). As a synth in
     * every other way. */
    JIM_MODULE_DRUM = 11,
    /* The page of a channel's expression (the expression service, below), on T2 in synth mode and in drum mode: it
     * shows the settings and asks for changes. No audio: process() is never called and may be null. It sits at the
     * channel's expression place, so its events come as any module's on screen (turns, taps, the keys it asks for,
     * JIM_EVENT_SHOWN). The expression itself is the core's: with no such module installed the notes play with the
     * settings as they are. */
    JIM_MODULE_SYNTH_EXPRESSION = 12,
    JIM_MODULE_DRUM_EXPRESSION = 13,
    /* The master: the master's own page, "open for whatever module developers want to do" (the owner, 2026-12-09;
     * ADR 0020, section 3): mixer mode's T2, shift + T2 the list of those installed (and "none"). The place is empty
     * until the owner chooses one. A page
     * as any module's (draw() or the kit's blocks from its parameters and `show`; turns, taps, the keys it asks for,
     * JIM_EVENT_SHOWN; idle(); the services its manifest declares). process() is optional: with one, it is given the
     * mixer's stereo sound BEFORE the master's effects and returns it in place (`in` and `out` are the same buffers,
     * as an effect's); the overload guard bypasses it as an effect. Without one (null) it is a page only and costs
     * the audio path nothing. It needs init, handle_event, and draw or a named first parameter. */
    JIM_MODULE_MASTER = 14,
} jim_module_kind;

/* The keys a module may ask for (its `keys` mask, bit 1 << key), delivered as JIM_EVENT_KEY while its mode is on
 * screen (tape.md: the tape needs the transport, the track keys, its edit keys and 1-8). The host keeps the rest.
 * Rec, play and stop reach every loaded module that asks for them, on any page; the host also asks the transport
 * for them (arm, start, stop), after the key, so a module hearing the key reads the state as it was before (stop with
 * the transport stopped: a second stop). */
typedef enum jim_module_key {
    JIM_MKEY_REC, JIM_MKEY_PLAY, JIM_MKEY_STOP, JIM_MKEY_LEFT, JIM_MKEY_RIGHT,
    JIM_MKEY_T1, JIM_MKEY_T2, JIM_MKEY_T3, JIM_MKEY_T4,
    JIM_MKEY_LIFT, JIM_MKEY_DROP, JIM_MKEY_SPLIT,
    JIM_MKEY_S1, JIM_MKEY_S2, JIM_MKEY_S3, JIM_MKEY_S4, JIM_MKEY_S5, JIM_MKEY_S6, JIM_MKEY_S7, JIM_MKEY_S8,
    JIM_MKEY_MIC, JIM_MKEY_SEQ,
    JIM_MKEY_MODE, /* the key of the mode showing the module, pressed again (the tempo page: tap) */
    JIM_MKEY_SHIFT, /* shift down and up, for a module that shows what shift will do (the tape lights the tracks
                     * shift + lift acts on); the host keeps shift's meaning for every key */
    JIM_MKEY_COUNT
} jim_module_key;
#define JIM_MKEY_BIT(k) (1u << (k))

/* What one of a module's keys does, for help: shown as the key's icon and a word or two, its shift
 * variant on the same line (the T keys in a row along the bottom, as they sit below the screen). */
typedef struct jim_key_help {
    uint8_t key;         /* a jim_module_key */
    const char *text;    /* what it does; null: nothing without shift */
    const char *shifted; /* with shift held; null: nothing */
} jim_key_help;

typedef enum jim_event_type {
    /* playing */
    JIM_EVENT_NOTE_ON = 1,
    JIM_EVENT_NOTE_OFF = 2,
    JIM_EVENT_BEND = 3,  /* pitch bend, `value` signed Q15: -1..+1 of the bend range */
    JIM_EVENT_EXPRESSION = 4, /* one note's own expression (per-note expression; MPE at the USB edge): `param` which
                               * (JIM_EXPRESS_*), `velocity` the note's id (0: `note` names it, by number, or
                               * JIM_NOTE_ALL: every note sounding), `value` a bend as JIM_EVENT_BEND's (signed Q15 of
                               * the expression's note bend range), a pressure or a timbre 0..Q15_MAX. An instrument
                               * with the shared voices hands the four to jim_voices_express */
    JIM_EVENT_STOP = 5,  /* all notes off, now (a note effect off, swapped or removed) */
    /* the controls */
    JIM_EVENT_PARAM = 6,
    JIM_EVENT_TURN = 7, /* an endless parameter turned (the module's `endless` mask): `param` which, `value` the detents
                         * (signed); the host keeps no value for it (a scrub: tape.md) */
    JIM_EVENT_TAP = 8, /* an encoder pressed: `param` the tap, 0..JIM_TAP_COUNT-1 (4-7 with shift) */
    JIM_EVENT_KEY = 9, /* a key the module asked for: `param` the jim_module_key, `velocity` 1 down 0 up, `note` 1 if
                        * shift was held */
    /* the page */
    JIM_EVENT_SHOWN = 10, /* the module's page came on screen (`value` 1) or went (0); a module that doesn't care
                           * ignores it, as it must every event type it doesn't know */
    JIM_EVENT_SETTING = 11, /* one of its `settings` changed on the settings page: `param` which, `value` the choice
                             * (0..n-1) */
    JIM_EVENT_SETTING_PRESS = 12, /* white pressed on one of its `settings` (issue #78): `param` which; a setting
                                   * that is an action (the tape's "bounce stems") starts on it, the rest ignore it */
    /* the undo (the history service, issue #127): only to a module with "history", only for its own steps */
    JIM_EVENT_UNDO = 13, /* one of its steps: `value` its id ((uint16_t)value), `velocity` 1 to undo it, 0 to do it
                          * again. Undo it as the player would see it put back; a step done again is as it was done */
    JIM_EVENT_HISTORY_GONE = 14, /* one of its steps left the history (the oldest past the limit, or undone and a new
                                  * step made): `value` its id. What it kept to undo or redo it may go */
} jim_event_type;
/* JIM_EVENT_EXPRESSION's `param` (jim/dsp/voice.h's jim_voice_expression, the same numbers). */
enum {
    JIM_EXPRESS_BEND = 0,     /* the note's own pitch bend, beside the channel's */
    JIM_EXPRESS_PRESSURE = 1, /* how hard the key is held down now */
    JIM_EXPRESS_TIMBRE = 2,   /* the third dimension (MIDI's controller 74) */
    JIM_EXPRESS_START = 0x80, /* added to one of the three: it came with the note's start, so it lands at once
                               * (any other is approached over a few milliseconds) */
};
#define JIM_NOTE_ALL 0xFFu /* JIM_EVENT_EXPRESSION's `note` with id 0: every note */
/* A note's id (E314): JIM_EVENT_NOTE_ON's and NOTE_OFF's `value`, 1..255, for a note that has its own expression:
 * two notes of one number with different ids are two notes, each ended by its own note off. 0: none (the unit's
 * keys, a sequencer, plain MIDI): the note is its number, as ever. A module that passes notes on (a note effect)
 * keeps `value` as it came. */
#define JIM_NOTE_ID(event) ((uint8_t)(event)->value)
/* NOTE_ON and NOTE_OFF carry shift in `param` bit 0 (endless stores a note with shift + a key). */
#define JIM_NOTE_SHIFT 0x1u

typedef struct jim_event {
    uint32_t frame;      /* position in the host's timeline, in frames */
    uint8_t type;        /* jim_event_type */
    uint8_t note;        /* NOTE_ON / NOTE_OFF: MIDI note number */
    uint8_t velocity;    /* NOTE_ON: 1..127; NOTE_OFF: the release velocity, 0 when the player gave none */
    uint8_t param;       /* PARAM: 0..JIM_PARAM_COUNT-1; TAP: 0..JIM_TAP_COUNT-1 */
    q15 value;           /* PARAM: 0..Q15_MAX; NOTE_ON / NOTE_OFF: the note's id (JIM_NOTE_ID; 0: none) */
} jim_event;

typedef struct jim_param_info {
    const char *name; /* 1 to JIM_NAME_MAX characters, or null: the control is unused (no block on the page, no
                       * help line, no event; a turn of its encoder does nothing). ADR 0020, section 4 */
    q15 initial;
} jim_param_info;

/* The tick counting, inside the transport (the transport service's state: `clock`). 96 ticks a beat. A
 * tick boundary inside a block is (1 - tick_fraction) x frames_per_tick away: multiplies only, no division. */
#define JIM_PPQN 96u
typedef struct jim_clock {
    uint32_t tick;                /* ticks since the start, at the block's first frame */
    uint32_t tick_fraction;       /* how far into that tick, 0..2^32-1 */
    uint32_t frames_per_tick_q16; /* frames a tick as heard (the tempo times the rate), Q16.16 */
    uint16_t bpm_x100;            /* heard: the tempo times the rate */
    uint8_t beats_per_bar;
    uint8_t running;              /* the transport plays */
} jim_clock;

/* The platform's inputs (the input service: config.input). Every input is a module (JIM_MODULE_INPUT: the mic, the
 * line in, a computer's sound over USB, the FM radio, the master, the sample library), and the route is the platform's
 * input it hears: the module asks for it (jim_input_route) at init and when its page is shown; a module that makes its
 * own sound (the library) is JIM_ROUTE_NONE. */
#define JIM_ROUTE_NONE 0u  /* the module makes the input (the library): no platform input */
#define JIM_ROUTE_MIC 1u   /* the built-in mic */
#define JIM_ROUTE_LINE 2u  /* the line input jack */
#define JIM_ROUTE_RADIO 3u /* the FM receiver (the radio service: config.radio) */
#define JIM_ROUTE_USB 4u   /* a computer's sound over USB audio */
/* The master (issue #84; the output into the input): what is heard, after the master's effects and the recorder,
 * before the click, 64 frames (1.5 ms) late, so a sampler samples the unit itself. The input channel is never heard
 * while on it (it would hear itself, louder each time round); the gain does nothing to it. */
#define JIM_ROUTE_MASTER 5u
#define JIM_ROUTES 6u
#define JIM_NOTES_MAX 16u /* events a note effect may give a chunk */

/* What a request answers when the core can't carry it out inside the call: it needs the core's own hands and stack
 * (the storage's requests, always; the sample library's for a module that runs isolated). The core then carries it
 * out as soon as the callback that asked has returned, and the service's state says how it went: `done` counts up,
 * `result` is what the request would have answered. Results land in the module's own memory (the pointer it gave,
 * which the core checks is an isolated module's own). Never a valid answer otherwise (no size or count is this big). */
#define JIM_ASKED 0x40000000
/* How such a request went, in its service's state. */
typedef struct jim_ask_status {
    uint32_t done;  /* counts the requests carried out (after the call that asked): moves when `result` is new */
    int32_t result; /* the last one's answer */
} jim_ask_status;

/* The sample library (capability "samples"; samples live apart from sounds, browsed from the mic key).
 * Main-loop code only (idle, background, load): it reads storage and may take milliseconds. Never from process() or
 * handle_event(). An isolated module asks from idle() or background() only: anywhere else its request is refused
 * (-1; -2 for read).
 *
 * A module that runs isolated (E272) asks the same way and is answered JIM_ASKED: the core carries the request out
 * when the callback returns (the entry or the frames into the module's own memory, a read at most
 * JIM_SAMPLES_READ_MAX bytes: ask again from where it ended), and `state` says how it went. Two requests a callback
 * at most (a third is refused). `state` is null for a module answered at once.
 *
 * Every audio file on the drive, where it is, by folder (ADR 0011). A sample is its path
 * ("content/audio/drum/kick.raw"); a folder is the directory holding it. The top ("") lists the folders that hold
 * audio, "samples" (JimOS's own) first. The drive is walked a step a main-loop pass, so rows may still be coming
 * (`indexing`). `read` gives a piece: a module loads a long sample over several idle() calls. */
#define JIM_SAMPLE_PATH_MAX 96u  /* characters in a sample's or a folder's path */
#define JIM_SAMPLE_SHOWN_MAX 40u /* characters in an entry's name as shown */
typedef struct jim_sample_entry {
    char path[JIM_SAMPLE_PATH_MAX + 1u];  /* the folder's or the file's */
    char name[JIM_SAMPLE_SHOWN_MAX + 1u]; /* a folder: its path; a file: its name without the extension */
    uint32_t bytes;                       /* a file's size; a folder: its files' sizes summed */
    uint32_t frames;                      /* a file's length in frames (44.1 kHz); a folder: how many files */
    uint8_t folder;
    int32_t id; /* a file's id for jim_input_take, good until the drive is walked again; -1 a folder */
} jim_sample_entry;
typedef struct jim_samples {
    int32_t (*count)(const char *folder); /* its rows ("" the top: the folders), or -1: no such folder */
    int (*entry)(const char *folder, uint32_t index, jim_sample_entry *out); /* 0, or -1 past the end */
    /* Up to max_bytes of 16-bit mono frames from frame `frame` (stereo mixed down): bytes read (0 past the end), -1 not
     * a sample, -2 the storage isn't ready (ask again later) */
    int32_t (*read)(const char *path, uint32_t frame, void *into, uint32_t max_bytes);
    int (*indexing)(void); /* 1 while the drive is still being walked */
    const jim_ask_status *state; /* an isolated module's: how its last request went; null: each is answered at once */
} jim_samples;
#define JIM_SAMPLES_READ_MAX 8192u /* bytes an isolated module's read gives at most */

/* The unit's motion (ADR 0009), the accelerometer, read-only, updated by the host in the main
 * loop (about 10 times a second on the OP-1). Milli-g on each axis: lying flat, z is about +1000. `readings` changes
 * whenever a new value comes; 0: none yet. Given only to a module declaring the capability "motion" (null
 * otherwise). Read it anywhere, process() included: three values, a tear between them harmless. */
typedef struct jim_motion {
    int16_t x_mg, y_mg, z_mg;
    uint16_t readings;
} jim_motion;

/* The multitrack's tracks (capability "tracks"): what the tape writes and the mixer reads, a chunk at a time. Read
 * only: there are no requests. The buffers are the core's, lent for the call (as a canvas is lent to draw()): they
 * hold this chunk and nothing after it.
 *   count   the mono tracks the multitrack has (its descriptor's `tracks`; 0: no multitrack is placed)
 *   lent    how many of `track` are lent for this chunk: `count` while a mixer mixes them, else 0
 *   track   inside process() only: each `frames` long (the call's own `frames`)
 * The multitrack, in its process(): with `lent`, it writes each track t < lent into track[t] (a 16-bit sample in a Q31
 * word's top half, at its own gain) and writes its outputs with the live sound it lets through; with `lent` 0 nobody
 * mixes them, and it sums them into its outputs itself. The mixer, in its process(): with `lent`, it reads the tracks
 * and its input (the live sound) and writes the mix; with 0 it passes its input. Any other module with the capability
 * may read the tracks in its process(): what the multitrack wrote for this chunk if it runs after it (the master's
 * effects, the recorder), the chunk before's otherwise. A track is written by the multitrack alone: an isolated
 * module that isn't it can't.
 *   stereo  bit p set: tracks 2p and 2p + 1 are a stereo pair, 2p its left and 2p + 1 its right (a mixer pans
 *           them hard left and right); each is still a mono track. The multitrack's word: it asks for it with
 *           jim_tracks_link (below), and the core keeps it here for everyone; 0 when no multitrack is placed
 *   silent  inside process() with `lent`: a word, bit t: track t is silent all this call. 0 as the multitrack's process()
 *           begins; it may set a track's bit instead of writing track[t], which then reads as zeros. The mixer may pass
 *           over such a track. Null: not in this call (write every track)
 * In the main loop (draw) read `count` and `stereo` only. Keep `config->tracks->state` in your state at init. */
#define JIM_TRACKS_MAX 16u
typedef struct jim_tracks_status {
    uint8_t count;
    uint8_t lent;
    volatile uint8_t stereo;
    uint8_t padding; /* 0 */
    q31 *track[JIM_TRACKS_MAX];
    uint16_t *silent;
} jim_tracks_status;
/* The levels (capability "levels"; ADR 0020, E356): how loud the live sound and each of the tape's tracks were, read
 * only. The core's audio path measures them once a chunk (at most 64 frames), from the first module given the service
 * on: one peak a chunk each, nothing held, nothing smoothed (a follower, a meter, a gate does that itself, at its own
 * speed).
 *   chunks  counts the chunks measured: up by one each chunk (0: none yet)
 *   live    the live sound: the channels summed (the synth, the drum, the input), before the tape; the larger channel's
 *           peak, 0-32767 (full scale)
 *   tracks  how many of `track` were measured this chunk: the multitrack's tracks while a mixer mixes them (the tracks
 *           service's `lent`), else 0 (nothing of the tape is measured then: its tracks are summed inside it)
 *   track   each track's peak as the mixer hears it (the tape's, at its own gain; a held mute scene's tracks fade to
 *           0), 0-32767; 0 past `tracks`
 * A chunk's levels are written after its sound is made: a modulator (which runs at a chunk's start) and any process()
 * read the chunk before's, a chunk (1.5 ms) late. Read them anywhere: each field whole, two a chunk apart at worst.
 * Not signalled: a page showing them says `animating`. */
typedef struct jim_levels_status {
    uint32_t chunks;
    uint16_t live;
    uint8_t tracks;
    uint8_t padding; /* 0 */
    uint16_t track[JIM_TRACKS_MAX];
} jim_levels_status;
typedef struct jim_levels_service {
    const jim_levels_status *state;
} jim_levels_service;
/* The song (E302; issue #48, "The six-minute tape: the design"): what a multitrack keeps on the storage, as
 * numbered chunks and one table, in a folder that is the core's. The multitrack's big memory (config.bulk) is then a
 * window on it: the core moves chunks between the two when asked, in the main loop, and the audio path only ever
 * reads and writes the memory. The multitrack's alone: `song` is null for every other module, and where the platform
 * has no storage (the memory is then all there is).
 *   ready        1 once the storage is mounted and the song's folder read (0 while it mounts, and during disk mode)
 *   table_bytes  the table's size as the storage has it; 0: no song yet
 *   chunks       chunk numbers are 0 to chunks - 1
 *   chunk_max    the most bytes a chunk may have
 *   room_kb      what the storage can still take, in KB (what it keeps in reserve left out)
 *   asked, done  requests taken and carried out, counted from the start, in order; request n's answer is
 *                result[n % JIM_SONG_RESULTS] once done > n: the bytes moved, or -1 (the storage refused: full, or
 *                failing)
 * The requests name a place in the module's own big memory by its offset `at`. Each is taken or refused (sixteen are
 * waiting, the song isn't ready, the place isn't inside the memory, a number out of range, or asked from the audio
 * path: ask from background()), and carried out later, a short step a main-loop pass, in the order asked. A request
 * taken is `asked` going up by one, and its number is what `asked` was: an isolated module is answered 0 before the
 * core has decided, so ask one a call and read `asked` at the next. The memory a request names is the core's to read
 * or write until it is done:
 *   fetch   chunk `chunk`'s first `bytes` bytes into memory, zeros where the storage has none (`urgent`: sooner, in
 *           bigger steps)
 *   keep    memory's `bytes` bytes to the storage as chunk `chunk`, replacing it
 *   commit  the table (`bytes` bytes, at most JIM_SONG_TABLE_MAX), after every keep asked before it; then every
 *           stored chunk whose bit isn't set in the bitmap at `used_at` (chunks / 8 bytes, chunk n bit n & 7 of byte
 *           n >> 3) is removed
 *   table   the table read back, at most `max` bytes
 * So a song on the storage is always whole: a table is written after the chunks it names and before the ones it
 * dropped are removed.
 * And one request that needs no song: the multitrack's alone, null for every other module:
 *   link    which neighbouring tracks are stereo pairs (the state's `stereo`, bit p: tracks 2p and 2p + 1). Taken
 *           at once, or for an isolated multitrack asked from the main loop (handle_event, background) and taken
 *           after the call: ask again while the state's `stereo` isn't yet what you asked. */
#define JIM_SONG_RESULTS 8u
#define JIM_SONG_CHUNKS 32768u
#define JIM_SONG_CHUNK_MAX (256u * 1024u)
#define JIM_SONG_TABLE_MAX (64u * 1024u)
typedef struct jim_tracks_song {
    volatile uint8_t ready;
    uint8_t padding[3]; /* 0 */
    uint32_t chunks, chunk_max;
    volatile uint32_t table_bytes, room_kb;
    volatile uint32_t asked, done;
    volatile int32_t result[JIM_SONG_RESULTS];
} jim_tracks_song;
typedef struct jim_tracks_service {
    const jim_tracks_status *state;
    const jim_tracks_song *song;
    int (*fetch)(const struct jim_tracks_service *tracks, uint32_t chunk, uint32_t at, uint32_t bytes, int urgent);
    int (*keep)(const struct jim_tracks_service *tracks, uint32_t chunk, uint32_t at, uint32_t bytes);
    int (*commit)(const struct jim_tracks_service *tracks, uint32_t at, uint32_t bytes, uint32_t used_at);
    int (*table)(const struct jim_tracks_service *tracks, uint32_t at, uint32_t max);
    int (*link)(const struct jim_tracks_service *tracks, uint32_t stereo);
} jim_tracks_service;
/* The song's requests: -1 where there is no song (another module's table, a platform without storage). */
static inline int jim_tracks_fetch(const jim_tracks_service *t, uint32_t chunk, uint32_t at, uint32_t bytes, int urgent)
{
    return t && t->fetch ? t->fetch(t, chunk, at, bytes, urgent) : -1;
}
static inline int jim_tracks_keep(const jim_tracks_service *t, uint32_t chunk, uint32_t at, uint32_t bytes)
{
    return t && t->keep ? t->keep(t, chunk, at, bytes) : -1;
}
static inline int jim_tracks_commit(const jim_tracks_service *t, uint32_t at, uint32_t bytes, uint32_t used_at)
{
    return t && t->commit ? t->commit(t, at, bytes, used_at) : -1;
}
static inline int jim_tracks_table(const jim_tracks_service *t, uint32_t at, uint32_t max)
{
    return t && t->table ? t->table(t, at, max) : -1;
}
/* The stereo pairs (the state's `stereo`): -1 where it isn't the multitrack's table. */
static inline int jim_tracks_link(const jim_tracks_service *t, uint32_t stereo)
{
    return t && t->link ? t->link(t, stereo) : -1;
}

/* The album (capability "album"): a recorder's memory as a ring over a recording longer than it (full-length album
 * sides), the core moving the audio between it and storage. The ring is the recorder's big memory (config.bulk): frame
 * f lives at bulk frame f % (bulk_bytes / 4). Read only (the name is asked for, below). The recording in storage is
 * one WAV and nothing beside it: its audio, its name, and what the recorder's save() gives when the recording ends,
 * kept in the file and given back to load() when the recording is read back (a WAV without it is read back too:
 * load() isn't called).
 *   saved       frames the core has taken to storage so far while recording: the recorder never records more than
 *                a ring past it (it stops instead: nothing unsaved is overwritten)
 *   first, end   the frames the ring holds now for playback, the core's to move (frames outside: silence, the
 *                playhead held until they come)
 * The core writes it in the main loop, process() reads it: each field whole. What the core needs to know of the
 * recorder is the contract's: bulk_recording, bulk_used, bulk_wanted. Null: no ring (the recording is what fits).
 * E360, E362: the recording's name is the recorder's (the owner, 2026-12-11): it keeps it in its own state, and the
 * core only lends it its text entry, so that the recorder needn't take the arrow keys, and writes the name the
 * recorder tells it into the WAV (a LIST/INFO chunk with INAM, after the audio).
 *   name()       asks for the core's text entry (the UI kit's): it opens over the album's page with the name last told
 *                in it; an orange click gives the name typed back (below), a blue click leaves it. Ask from idle() or
 *                background() while the album's page shows: 0 asked, -1 not.
 *   name, named  the name typed in the entry, or the name of a recording read back, ended, and how many names the
 *                core has given: when `named` changes, the recorder takes `name` (from idle() or background()) as
 *                its own, and tells it. Written by the main loop
 *   tell()       the recorder's name now ("" none: a new recording is unnamed), for the WAV: called from idle() or
 *                background() whenever it changes. The core writes it into the recording when it is saved, and a
 *                name told after that rewrites the WAV in the background. 0 told, -1 not (try again)
 *   frames, given  the length in frames of the recording the storage holds, and how many lengths the core has given:
 *                when `given` changes, the recorder, unless it is recording, takes `frames` as its recording's length
 *                (from idle() or background()). Given when a recording is read back (after load(), if the file held
 *                a saved state), and when one ends shorter than the recorder made it (the storage full). Written by
 *                the main loop */
#define JIM_ALBUM_NAME_MAX 16u
typedef struct jim_album_status {
    volatile uint32_t saved, first, end;
    char name[JIM_ALBUM_NAME_MAX + 1u];
    volatile uint32_t named, frames, given;
} jim_album_status;
typedef struct jim_album_service {
    const jim_album_status *state;
    int (*name)(const struct jim_album_service *a);
    int (*tell)(const struct jim_album_service *a, const char *name);
} jim_album_service;
static inline int jim_album_name(const jim_album_service *a)
{
    return a && a->name ? a->name(a) : -1;
}
static inline int jim_album_tell(const jim_album_service *a, const char *name)
{
    return a && a->tell && name ? a->tell(a, name) : -1;
}

/* ---- services (ADR 0020, section 2): what a module uses from the OS, each a small table in its config, given only to
 * a module that declares its capability in module.json (null otherwise, and null on a platform without it). ---- */

#ifndef JIM_LOG_LEVEL_DEFINED /* also in jim/hal.h, the same definition: the two headers share no layer to keep it in */
#define JIM_LOG_LEVEL_DEFINED
typedef enum jim_log_level {
    JIM_LOG_DEBUG,
    JIM_LOG_INFO,
    JIM_LOG_WARN,
    JIM_LOG_ERROR,
} jim_log_level;
#endif

/* The log (capability "log"): a line into JimOS's log (`jimos log`, the simulator's stderr),
 * which the core prefixes with the module's id: "[  12.345] info  com.example.hum: hello". At most JIM_LOG_LINE_MAX
 * characters (the rest is cut); control characters become spaces. From anywhere, process() included: the core copies
 * the line and writes it out from the main loop. Rate-limited per module (JIM_LOG_RATE a second, bursts of
 * JIM_LOG_BURST): over it a line is dropped, and the core says how many were ("N lines suppressed") with the next one
 * it lets through. write: 0 written or queued, -1 dropped. No state, no change signal. */
#define JIM_LOG_LINE_MAX 63u
#define JIM_LOG_RATE 10u
#define JIM_LOG_BURST 20u
typedef struct jim_log_service {
    int (*write)(const struct jim_log_service *log, uint32_t level, const char *text);
} jim_log_service;

/* config->log's write, checking for null: jim_log(config->log, JIM_LOG_INFO, "hello"). Keep `config->log` in the
 * state at init (a pointer to the core's table, not into the state). */
static inline int jim_log(const jim_log_service *log, uint32_t level, const char *text)
{
    return log ? log->write(log, level, text) : -1;
}

/* The undo's history (capability "history"; issue #127). Shift + stop takes back the last step, from any page; held,
 * the history is a list to go back through and forward again. Every parameter the host keeps a value for is a step on
 * its own, recorded by the core: a module needs nothing for those. This is for the rest, a module's own changes (a
 * take recorded, an edit, a pattern's notes): step() says one was made, with the module's own id for it (0..65535)
 * and its name for the list and the pop-up ("take", "lift"; at most JIM_NAME_MAX characters). The module keeps what
 * undoing it needs; the core sends JIM_EVENT_UNDO to undo it (velocity 1) or do it again (0), and
 * JIM_EVENT_HISTORY_GONE when the step leaves the history. Steps are in the order made; one undo is the last.
 * From the main loop only, background() or idle(), and only the module's own (the core knows which place called):
 * -1 from process(), handle_event() or init(), so a change made there is recorded from the next background(). A step
 * whose module leaves its place leaves the history. wipe(): every step the place made leaves (each told, as above),
 * for a change that can't be undone across (the tape erased: the room its steps kept is freed); from the main loop
 * too. No state, no change signal. */
typedef struct jim_history_service {
    int (*step)(const struct jim_history_service *history, uint32_t id, const char *name);
    int (*wipe)(const struct jim_history_service *history);
} jim_history_service;

/* config->history's step, checking for null. */
static inline int jim_history_step(const jim_history_service *history, uint32_t id, const char *name)
{
    return history ? history->step(history, id, name) : -1;
}

/* config->history's wipe, checking for null. */
static inline int jim_history_wipe(const jim_history_service *history)
{
    return history ? history->wipe(history) : -1;
}

/* How every service is shaped (ADR 0020, section 2): `state`, a small struct the core keeps current, read anywhere
 * (process() included: each field is whole, a tear between two fields harmless); requests, functions that ask the core
 * (0: asked, -1: refused, a value out of range or the core's queue full), which decides and carries them out between
 * audio blocks or in the main loop, so the state follows a little later; and change: the state's settings are among the
 * core's signals (ADR 0017), so the page showing them is drawn again when one changes. What moves all the time (a
 * level, the seconds) isn't signalled: a page showing it says `animating`. Keep the table's pointer in your state at
 * init (it points at the core's table, not into your state). */

/* The FM receiver (capability "radio"; null on a platform without one). The receiver is the core's, powered
 * while the input's route is the radio (JIM_ROUTE_RADIO): tune and seek are requests, and the state follows what the
 * receiver reports, a few times a second. Frequencies in 10 kHz (9370: 93.7 MHz). The de-emphasis (issue #66) is the
 * region's: 75 us in the Americas and Korea, 50 us elsewhere. The core keeps it across restarts and the receiver
 * takes it at once, powered or not; the state says it as soon as the core has taken the request. */
#define JIM_RADIO_DEEMPHASIS_50 50u /* microseconds */
#define JIM_RADIO_DEEMPHASIS_75 75u /* the core's until asked otherwise */
typedef struct jim_radio_status {
    uint16_t freq;               /* tuned to; 0: not known yet */
    uint16_t freq_min, freq_max; /* the band's limits (6400 and 10800: 64 to 108 MHz) */
    uint8_t rssi;                /* the received signal, dBuV */
    uint8_t snr;                 /* its signal to noise, dB */
    uint8_t busy;                /* powering up, tuning or seeking */
    uint8_t deemphasis;          /* the de-emphasis, microseconds: 50 or 75 (issue #66) */
} jim_radio_status;
typedef struct jim_radio_service {
    const jim_radio_status *state;
    int (*tune)(const struct jim_radio_service *radio, uint32_t freq); /* within the band, else refused */
    int (*seek)(const struct jim_radio_service *radio, int direction); /* the next station up (> 0) or down (< 0) */
    int (*deemphasis)(const struct jim_radio_service *radio, uint32_t us); /* 50 or 75, else refused (issue #66) */
} jim_radio_service;
static inline int jim_radio_tune(const jim_radio_service *radio, uint32_t freq)
{
    return radio ? radio->tune(radio, freq) : -1;
}
static inline int jim_radio_seek(const jim_radio_service *radio, int direction)
{
    return radio ? radio->seek(radio, direction) : -1;
}
static inline int jim_radio_deemphasis(const jim_radio_service *radio, uint32_t us)
{
    return radio ? radio->deemphasis(radio, us) : -1;
}

/* The power (capability "power"; null on a platform without a battery): read only. The core keeps it from the
 * platform's gauge and its USB port, about once a second. */
typedef struct jim_power_status {
    int8_t percent;   /* the battery's charge, 0-100 (an estimate); -1: not known yet */
    uint8_t charging; /* the battery is charging */
    uint8_t low;      /* it is about to run out: the unit goes to standby soon */
    uint8_t usb;      /* the USB cable carries power: a computer or a charger, the battery full or not */
    uint8_t computer; /* a computer is talking on the USB cable (0 for a charger, and for a computer asleep) */
    /* E483: the platform's gauge, read every few seconds; all 0 where there is none, or before it has read */
    int16_t current_ma;    /* into the battery, or out of it (negative), over about the last minute */
    uint16_t charge_mah;   /* what the battery holds now (an estimate, as the percent) */
    uint16_t capacity_mah; /* what it holds full; 0: none of the three is known */
} jim_power_status;
typedef struct jim_power_service {
    const jim_power_status *state;
} jim_power_service;
/* What jim_ui_bar's `power` shows (jim/ui.h, its bolt): 1 charging, 2 plugged in, 0 on the battery (or no service). */
static inline int jim_power_bar(const jim_power_service *power)
{
    return !power ? 0 : power->state->charging ? 1 : power->state->usb ? 2 : 0;
}

/* The time (capability "time"; null on a platform without a clock): the date and the time of day from the
 * platform's real-time clock, and the seconds since JimOS started. Read only (setting the clock is a capability
 * of its own: `time-set`, below). The core reads the clock a few times a second. In the main loop (draw,
 * idle, show) the fields agree; in process() read `day_seconds` or `uptime_s`, one word each. The signal follows the
 * minute: a page showing seconds says `animating`. */
typedef struct jim_time_status {
    uint16_t year;        /* 2026 */
    uint8_t month, day;   /* 1-12, 1-31 */
    uint8_t hour, minute, second;
    uint8_t weekday;      /* 0 Monday .. 6 Sunday */
    uint8_t set;          /* 1: the clock was set at some time; 0: it counts from its reset, the date means nothing */
    uint32_t day_seconds; /* seconds since midnight */
    uint32_t uptime_s;    /* seconds since JimOS started */
} jim_time_status;
typedef struct jim_time_service {
    const jim_time_status *state;
} jim_time_service;

/* Setting the clock (capability "time-set"; null without it, and on a platform without a clock; E278). It changes
 * the unit's time for everything, so the tools name it to the owner at install. One request: the date and the time of
 * day it is now, as the unit keeps them (local time: the unit has no zone). The core checks it (a real date,
 * 2011-01-01 to 2099-09-18: what the real-time clock's day count holds; hour 0-23, minute and second 0-59) and asks
 * the platform in the main loop; a real-time clock takes a new time on its own tick, so the time service's state reads
 * it up to two seconds later (the seconds that pass meanwhile are added), and its signal follows. 0: asked; -1:
 * refused (not such a date, or the core's queue is full). Ask only when the unit's owner said so: a key on your page,
 * never by itself. */
typedef struct jim_time_set_service {
    int (*set)(const struct jim_time_set_service *s, uint32_t year, uint32_t month, uint32_t day, uint32_t hour,
               uint32_t minute, uint32_t second);
} jim_time_set_service;
static inline int jim_time_set(const jim_time_set_service *s, uint32_t year, uint32_t month, uint32_t day,
                               uint32_t hour, uint32_t minute, uint32_t second)
{
    return s ? s->set(s, year, month, day, hour, minute, second) : -1;
}

/* The input channel (capability "input"): which of the platform's inputs it hears, its gain, whether it is heard
 * with the other channels (monitoring: the mic key; what is heard is what the tape records), its level, and whether a
 * cable is in the input jack. The core publishes route, monitor and the gains before each chunk, so in process() they
 * hold still and agree. The requests land before the next chunk; the platform's part (the input switched, the gain set)
 * follows in the main loop. */
typedef struct jim_input_status {
    uint8_t route;        /* JIM_ROUTE_*: the platform's input heard; JIM_ROUTE_NONE: an input module makes the sound */
    uint8_t monitor;      /* heard (and so recorded) */
    uint8_t cable;        /* a cable is in the input jack */
    uint8_t padding;      /* 0 */
    int16_t gain_half_db; /* asked for: -48 to +80 (-24 to +40 dB) */
    int16_t gain_applied; /* what the hardware gave, half dB */
    uint16_t peak;        /* the input channel's level, 0-32767 (full scale): each chunk's peak, falling back over about
                           * 0.2 s; measured before monitoring, so it shows with monitoring off. Not signalled. */
} jim_input_status;
typedef struct jim_input_service {
    const jim_input_status *state;
    int (*set_route)(const struct jim_input_service *input, uint32_t route);  /* a JIM_ROUTE_*, else refused */
    int (*set_gain)(const struct jim_input_service *input, int32_t half_db);  /* kept within -48..+80 */
    int (*set_monitor)(const struct jim_input_service *input, int on);
    /* A sample's id (jim_sample_entry.id) for the sample-based instrument on screen: the core reads it from storage and
     * loads it (main loop). An id from an older walk of the drive is refused there: the drive changed, so it may name
     * another file. A negative id is refused here. */
    int (*take_sample)(const struct jim_input_service *input, int32_t id);
} jim_input_service;
static inline int jim_input_route(const jim_input_service *input, uint32_t route)
{
    return input ? input->set_route(input, route) : -1;
}
static inline int jim_input_gain(const jim_input_service *input, int32_t half_db)
{
    return input ? input->set_gain(input, half_db) : -1;
}
static inline int jim_input_monitor(const jim_input_service *input, int on)
{
    return input ? input->set_monitor(input, on) : -1;
}
static inline int jim_input_take(const jim_input_service *input, int32_t id)
{
    return input ? input->take_sample(input, id) : -1;
}

/* The output (capability "output"): what the unit's sound goes out through and how loud it is. Read only: there
 * are no requests. The core keeps it in the main loop but the peak, which the audio path measures on what leaves the
 * core (after the master's effects, the recorder and the click; before the volume knob, which is the platform's). */
typedef struct jim_output_status {
    uint8_t speaker;   /* the built-in speaker plays (off while a cable is in the output jack) */
    uint8_t cable;     /* a cable is in the output jack */
    uint8_t padding[2]; /* 0 (what a computer hears: the usb-out service, issue #124) */
    int16_t volume;    /* the volume knob, 0 (down) to 1000 (up); -1: the platform reads none */
    int16_t load;      /* the audio path's share of its time over the last second, per mille; -1: not measured here.
                        * Not signalled. */
    uint16_t peak;     /* the master's level, 0-32767 (full scale): each chunk's peak, falling back over about 0.2 s.
                        * Not signalled. */
} jim_output_status;
typedef struct jim_output_service {
    const jim_output_status *state;
} jim_output_service;

/* The transport (capability "transport"): the song's time, which every sequencer, the tape and anything synced to
 * the tempo read, and the requests that change it. The OP-1's rule: a rate (the tape's speed) moves what is heard, the
 * tempo page shows it; setting the tempo resets the rate to 1, a new grid. The tape is the song's timeline: `locate`
 * puts the tick where its head is.
 *
 * The core publishes the state before each chunk, so in process() and handle_event() it holds still and agrees: read
 * `transport->state` directly there (keep `&transport->state->clock` at init). In the main loop (draw, idle,
 * background) the audio path may publish under the reader: take a consistent copy with jim_transport_read.
 *
 * Requests land before the next chunk, in the order asked, the last one winning. 0: asked; -1: refused (a value out of
 * range, or this chunk's queue full: 16 a context). `changed_by` says who asked last, so a module can tell its own
 * change coming back from another's: 0 the core (a key, the shell), else the asking module's `who`. Two copies of one
 * module share a `who`. */
typedef struct jim_transport_status {
    volatile uint32_t serial; /* odd while the core writes it (jim_transport_read) */
    jim_clock clock;     /* heard: the position in ticks, their length, bpm_x100 = tempo x rate; beats_per_bar;
                          * running: the transport plays */
    uint32_t rate_q16;   /* the playback rate asked for (65536: as recorded; 32768-131072) */
    uint32_t grid_q16;   /* a tick at the tempo, rate 1: frames as recorded, where the tape's bars are (Q16) */
    uint16_t tempo_x100; /* the tempo asked for (40-300 BPM, x100) */
    uint8_t armed;       /* rec is held */
    uint8_t recording;   /* something records (the tape says so: `record`) */
    uint8_t changed_by;  /* who asked last: 0 the core, else a module's `who` */
    /* The song's groove, resolved (ADR 0014): a sequencer asks jim_groove_at(&state->groove, tick, beats_per_bar) how
     * late a step sounds and how its velocity is scaled, and holds its steps back with a jim_groove_queue. */
    jim_groove groove;
} jim_transport_status;
typedef struct jim_transport_service {
    const jim_transport_status *state;
    uint8_t who; /* this module, as `changed_by` names it (1-255) */
    int (*set_tempo)(const struct jim_transport_service *t, uint32_t bpm_x100); /* kept within 40-300 BPM; the rate 1 */
    int (*set_meter)(const struct jim_transport_service *t, uint32_t beats);    /* beats a bar, 1-16, else refused */
    int (*set_rate)(const struct jim_transport_service *t, uint32_t rate_q16);  /* kept within 32768-131072; 0 refused */
    int (*start)(const struct jim_transport_service *t);                        /* running */
    int (*stop)(const struct jim_transport_service *t);                         /* not running, not recording */
    int (*arm)(const struct jim_transport_service *t, int on);                  /* rec held */
    int (*record)(const struct jim_transport_service *t, int on);               /* recording (the tape's say) */
    /* The song's position: frames at rate 1 from its start (up to 2^31 - 1); the tick there, on the next chunk */
    int (*locate)(const struct jim_transport_service *t, uint32_t frames);
    /* The song's groove (ADR 0014): a JIM_GROOVE_* and an amount, -100..100 (0 none), else refused */
    int (*set_groove)(const struct jim_transport_service *t, uint32_t type, int amount);
} jim_transport_service;
static inline int jim_transport_tempo(const jim_transport_service *t, uint32_t bpm_x100)
{
    return t ? t->set_tempo(t, bpm_x100) : -1;
}
static inline int jim_transport_meter(const jim_transport_service *t, uint32_t beats)
{
    return t ? t->set_meter(t, beats) : -1;
}
static inline int jim_transport_rate(const jim_transport_service *t, uint32_t rate_q16)
{
    return t ? t->set_rate(t, rate_q16) : -1;
}
static inline int jim_transport_start(const jim_transport_service *t)
{
    return t ? t->start(t) : -1;
}
static inline int jim_transport_stop(const jim_transport_service *t)
{
    return t ? t->stop(t) : -1;
}
static inline int jim_transport_arm(const jim_transport_service *t, int on)
{
    return t ? t->arm(t, on) : -1;
}
static inline int jim_transport_record(const jim_transport_service *t, int on)
{
    return t ? t->record(t, on) : -1;
}
static inline int jim_transport_locate(const jim_transport_service *t, uint32_t frames)
{
    return t ? t->locate(t, frames) : -1;
}
static inline int jim_transport_groove(const jim_transport_service *t, uint32_t type, int amount)
{
    return t ? t->set_groove(t, type, amount) : -1;
}
/* The transport's state read from the main loop (draw, idle, background): a consistent copy. */
static inline void jim_transport_read(const jim_transport_service *t, jim_transport_status *out)
{
    const jim_transport_status *state = t->state;
    uint32_t before;
    do {
        before = state->serial;
        __asm__ volatile("" ::: "memory");
        *out = *state;
        __asm__ volatile("" ::: "memory");
    } while ((before & 1u) || before != state->serial);
}

/* The screen (capability "screen"): what a module may know about it that isn't a picture (drawing is the
 * contract's: draw() and the UI kit, onto a canvas the core lends). Read only. The core keeps it in the main loop;
 * the safe area is signalled, the refresh count is not. Whether the module's own page is showing is each copy's own
 * and comes as JIM_EVENT_SHOWN. */
typedef struct jim_screen_status {
    uint16_t width, height; /* the whole screen, pixels */
    /* The safe area, the part the bezel doesn't hide: x0 <= x < x1, y0 <= y < y1 (the UI kit lays out inside it:
     * jim_ui_safe gives the same) */
    uint16_t safe_x0, safe_y0, safe_x1, safe_y1;
    uint32_t refresh_us;    /* the time of one refresh of the panel (23.8 ms on the OP-1: 42 a second); 0: the platform
                             * has no refresh to lock to */
    uint32_t refreshes;     /* how many since start, as of the last main-loop pass. Not signalled. */
} jim_screen_status;
typedef struct jim_screen_service {
    const jim_screen_status *state;
} jim_screen_service;

/* Setting the screen (capability "screen-set"; null unless declared). It changes the unit for every page, so the
 * tools name it to the owner at install. The safe area as the pixels hidden on each side, 0-255: the core applies it
 * in the main loop and logs it, until the next start; one that leaves less than half the screen either way is refused
 * there. */
typedef struct jim_screen_set_service {
    int (*safe_area)(const struct jim_screen_set_service *set, uint32_t left, uint32_t top, uint32_t right,
                     uint32_t bottom);
} jim_screen_set_service;
static inline int jim_screen_set_safe_area(const jim_screen_set_service *set, uint32_t left, uint32_t top,
                                           uint32_t right, uint32_t bottom)
{
    return set ? set->safe_area(set, left, top, right, bottom) : -1;
}

/* The system (capability "system"): JimOS itself and the module's own place in it. Read only. The core keeps the
 * state in the main loop, the memory figures about once a second. Nothing of it is signalled: a page showing the free
 * memory says `animating`. */
struct jim_module;
typedef struct jim_system_status {
    const char *os_version;  /* JimOS's version, "0.1.4" */
    uint32_t os_version_number; /* the same: major << 16 | minor << 8 | patch */
    uint32_t abi;            /* the module ABI the core speaks (JIM_MODULE_ABI_VERSION when the core was built) */
    /* Free memory by kind (docs/memory.md), bytes: fast memory (L1 on the unit) not yet given to a module's state, of
     * `fast_bytes` in all; the largest block of big memory (SDRAM) a module's `bulk_size` could still be given. Roles'
     * own shares aren't counted. */
    uint32_t fast_free, fast_bytes;
    uint32_t big_free;
} jim_system_status;
/* One installed module, as the core copied it when the table was given: never a pointer into another module's file,
 * so a utility reads it isolated as well as privileged. `runs`: how it runs (ADR 0019): isolated, or privileged (its
 * manifest's `"privileged": true`). `declared`: the capabilities its file's manifest declares, as bits, which it
 * therefore has (ADR 0020, section 1: declared is given); `changes`: those of `declared` that keep or change something
 * on the unit (storage, screen-set, time-set), for a page that names them. */
#define JIM_SYSTEM_NAME_MAX 24u
enum { JIM_SYSTEM_ISOLATED = 0, JIM_SYSTEM_PRIVILEGED = 1 };
typedef struct jim_system_installed {
    char name[JIM_SYSTEM_NAME_MAX]; /* its descriptor's name, cut to fit, ended */
    uint8_t kind;                   /* jim_module_kind */
    uint8_t runs;                   /* JIM_SYSTEM_* */
    uint8_t padding[2];             /* 0 */
    uint32_t state_size; /* its descriptor's */
    uint32_t declared, changes;
} jim_system_installed;
typedef struct jim_system_service {
    const jim_system_status *state;
    const char *id;   /* the module's own id (its descriptor's) */
    uint32_t version; /* its file's version (its manifest's): major << 16 | minor << 8 | patch */
    /* What is installed, for a utility (the stack): every module loaded, each once, in the order they were read, as
     * the core copied them when the utility was given this table (its page opened). Read-only; null and 0 for the
     * others. */
    const jim_system_installed *installed;
    uint32_t installed_count;
    /* For the same utility (null for the others): a capability bit's manifest name ("storage"; null: no such
     * capability. The bits are 0x100 << n, n from 0). */
    const char *(*capability)(uint32_t bit);
} jim_system_service;

/* A module's own files (capability "storage"; null unless declared, and on a platform without storage). The
 * module's folder on the unit's storage is data/<its id>/: it sees that folder and nothing else, by file name. The core
 * carries every request out with its own store (ADR 0011):
 *   names   1 to JIM_STORAGE_NAME_MAX characters of a-z, 0-9, space, '.', '_' and '-', not starting with '.': no path,
 *           no folder inside the folder (the core's own rule for a file name, jim/store.h)
 *   sizes   none of JimOS's making (the owner, 2026-12-09): a file is as large as the store takes, the folder
 *           holds as many as the drive has room for, and nothing rations the writes. A write that doesn't fit is
 *           answered JIM_STORAGE_FAILED. A read gives at most JIM_STORAGE_READ_MAX bytes: ask again from where it
 *           ended. The flash wears with every write, and the drive is everyone's: save when something has settled,
 *           not as it moves, and keep what you keep small.
 * Asked from idle() or background() only, never from process(). A request is answered JIM_ASKED (or a negative code
 * when it can't even be taken): the core carries it out from the main loop's top when the callback has returned, where
 * the storage's work has the stack and the time it needs, reading from or writing into the module's own memory, and
 * `state->done` counts up with `state->result` the answer: 0 or the bytes read, or a negative JIM_STORAGE_* code. Two
 * requests a callback at most. An isolated module asking from anywhere else is answered JIM_STORAGE_NOT_NOW, and a
 * pointer that isn't its own memory JIM_STORAGE_REFUSED. A write replaces the whole file: afterwards the old one or
 * the new, never half (the store's). The owner sees the folder in disk mode and with `jimos ls data/<id>`.
 *
 * A file larger than the module's memory (issue #78: a track rendered as a WAV) is written as it grows: `open` it
 * with `head_bytes` of header to come (at most JIM_STORAGE_HEAD_MAX), `append` its body a piece at a time (the answer:
 * how many bytes were taken, at most JIM_STORAGE_READ_MAX a request; 0: the store is busy, offer them again), then
 * `close` with the header, asked again while it answers 1 (not done yet), until 0 (the file is whole) or a negative
 * code (it failed: the old file stays). `close` with no header drops it: nothing of it is written. Until it is whole
 * the old file is the one read. One such file is written at a time in all JimOS: `open` answers JIM_STORAGE_BUSY while
 * another is (another module's, the album's, a computer's push): ask again later. A module unloaded with one open has
 * it dropped. */
#define JIM_STORAGE_NAME_MAX 24u
#define JIM_STORAGE_HEAD_MAX 512u
#define JIM_STORAGE_READ_MAX 8192u
enum {
    JIM_STORAGE_BAD_NAME = -1,  /* not a file name (above) */
    JIM_STORAGE_NOT_READY = -2, /* the storage isn't mounted yet, or a computer has it (disk mode): ask again later */
    JIM_STORAGE_NO_FILE = -3,   /* no such file (or, for list, no entry at that index) */
    JIM_STORAGE_FAILED = -4,    /* the storage refused it (no room on the drive, or for a file that large at once) */
    JIM_STORAGE_NOT_NOW = -5,   /* asked from the audio path or outside idle() and background(), or a third request */
    JIM_STORAGE_REFUSED = -6,   /* an isolated module's pointer isn't its own memory, or it didn't declare storage */
    JIM_STORAGE_BUSY = -7,      /* open: another file is being written as it grows; ask again later */
};
typedef struct jim_storage_entry {
    char name[JIM_STORAGE_NAME_MAX + 1u];
    uint8_t padding[3]; /* 0 */
    uint32_t bytes;
} jim_storage_entry;
typedef struct jim_storage_status {
    uint32_t done;   /* counts the requests carried out (jim_ask_status's) */
    int32_t result;  /* the last one's answer */
    uint32_t free_bytes; /* bytes free on the drive, as of the last list, write or remove (0 before the first) */
    uint32_t used;   /* bytes the folder holds and how many files, as of the same */
    uint32_t files;
} jim_storage_status;
typedef struct jim_storage_service {
    const jim_storage_status *state;
    /* The `index`-th file of the folder, in name order, into `out`: 0, or JIM_STORAGE_NO_FILE past the last */
    int32_t (*list)(const struct jim_storage_service *s, uint32_t index, jim_storage_entry *out);
    /* Up to `max` bytes of the file from `offset` into `into`: the bytes read (0 at its end) */
    int32_t (*get)(const struct jim_storage_service *s, const char *name, uint32_t offset, void *into, uint32_t max);
    /* The whole file, replacing the old one: 0 */
    int32_t (*put)(const struct jim_storage_service *s, const char *name, const void *data, uint32_t bytes);
    int32_t (*remove)(const struct jim_storage_service *s, const char *name); /* 0, or JIM_STORAGE_NO_FILE */
    /* Issue #78: a file written as it grows (above). Null in a core older than it. */
    int32_t (*open)(const struct jim_storage_service *s, const char *name, uint32_t head_bytes);
    int32_t (*append)(const struct jim_storage_service *s, const void *data, uint32_t bytes);
    int32_t (*close)(const struct jim_storage_service *s, const void *head);
} jim_storage_service;
static inline int32_t jim_storage_list(const jim_storage_service *s, uint32_t index, jim_storage_entry *out)
{
    return s ? s->list(s, index, out) : JIM_STORAGE_REFUSED;
}
static inline int32_t jim_storage_read(const jim_storage_service *s, const char *name, uint32_t offset, void *into,
                                       uint32_t max)
{
    return s ? s->get(s, name, offset, into, max) : JIM_STORAGE_REFUSED;
}
static inline int32_t jim_storage_write(const jim_storage_service *s, const char *name, const void *data,
                                        uint32_t bytes)
{
    return s ? s->put(s, name, data, bytes) : JIM_STORAGE_REFUSED;
}
static inline int32_t jim_storage_remove(const jim_storage_service *s, const char *name)
{
    return s ? s->remove(s, name) : JIM_STORAGE_REFUSED;
}
static inline int32_t jim_storage_open(const jim_storage_service *s, const char *name, uint32_t head_bytes)
{
    return s && s->open ? s->open(s, name, head_bytes) : JIM_STORAGE_REFUSED;
}
static inline int32_t jim_storage_append(const jim_storage_service *s, const void *data, uint32_t bytes)
{
    return s && s->append ? s->append(s, data, bytes) : JIM_STORAGE_REFUSED;
}
/* `head` null: the file dropped. */
static inline int32_t jim_storage_close(const jim_storage_service *s, const void *head)
{
    return s && s->close ? s->close(s, head) : JIM_STORAGE_REFUSED;
}

/* The expression (capability "expression"; ADR 0020, section 3, E283): how a channel's notes are played, the same
 * for every instrument put on the channel. It is the core's state, kept with the sound, exactly as the transport is
 * the core's: an instrument reads it and plays by it; an expression module (JIM_MODULE_SYNTH_EXPRESSION,
 * JIM_MODULE_DRUM_EXPRESSION) is the page that shows it and asks for changes. A module's table is its own channel's:
 * the synth channel's for a synth and a synth expression, the drum channel's for a drum and a drum expression; null
 * for any other type, and for a module that didn't declare the capability.
 *
 * The state is a row of settings, each a Q15 value 0..Q15_MAX, `count` of them, and for the synth channel two shapes
 * beside it: the envelope's curve and the tuning. What each means is the channel's:
 *
 *   The synth channel (jim/dsp/voice.h's jim_voice_setting, played by jim_voices):
 *     0..3 the expression module's own four values: the core keeps them (and saves them with the sound) and plays
 *          nothing by them. JimOS's page (modules/playstyle) keeps its attack, decay, sustain and release knobs
 *          there (defaults 5570, 26541, 22936, 25230) and makes the curve from them.
 *     4 play mode   default 0       a choice of four, at i * Q15_MAX / 3: 0 poly, 10922 mono, 21844 legato, 32767
 *                                   unison (a value between two is the nearer)
 *     5 glide       default 0       0: off; otherwise a time of 5 ms .. 2 s
 *     6 unison      default 9830    the detune between unison's outer voices and the note: 0 .. 50 cents
 *     7 bend range  default 2621    0 .. 24 semitones, rounded to whole ones (the default: 2)
 *     8..15 velocity, key tracking, the voices: jim/dsp/voice.h
 *     16 note bend  default 16383   the range of a note's own bend (JIM_EVENT_EXPRESSION): 0 .. 96 semitones,
 *                                   rounded to whole ones (the default: 48, MPE's)
 *     17 pressure   default 32767   a choice of two: 0 off, 32767 level: what a note's pressure does to its level
 *     18 bend glide default 5242    how long a bend (the channel's, a note's own) takes to arrive, as the
 *                                   LFO's speed: 0..16383 free, 0 at once, otherwise a time constant of 1 ms .. 2 s
 *                                   exponential in the value; 16384..32767 synced to the tempo, a choice of six at
 *                                   16384 + i * 16383 / 5: 1/32, 1/16, 1/8, 1/4, 1/2 note, a bar. The default is the
 *                                   bend as it always was: 1/16 of the distance a 32-frame tick (11.2 ms)
 *   The synth channel's curve (`curve`, jim/dsp/curve.h's jim_curve): the envelope every voice plays: level over time
 *     while the key is held, where it waits, level over time after the release. Default: the classic four-stage
 *     curve (jim_curve_classic) at the four defaults above.
 *   The synth channel's tuning (`tuning`, jim/dsp/voice.h's jim_tuning): twelve offsets from equal temperament and a
 *     reference, in tenths of a cent. Default: all 0 (twelve-tone equal temperament, A = 440 Hz).
 *   The drum channel (count 4; jim/dsp/drum_env.h's jim_drum_env_setting, the dynamic envelope over each hit; no
 *   curve and no tuning: both null):
 *     0 attack      default 32767   the level at the hit's start, linear: 0 .. 1
 *     1 middle      default 32767   the plateau's level
 *     2 release     default 32767   the level at the hit's end
 *     3 region      default 16383   where the plateau sits: it starts at value x 2/3 of the hit and lasts a third
 *
 *   The tempo a synced setting follows (`frames_per_tick_q16`, `beats_per_bar`: the transport's clock's, as heard):
 *   published with the synth channel's settings, and kept current (the serial moved on) while setting 18 is
 *   synced; JIM_EXPRESSION_FOLLOW hands it to the voices.
 * The defaults and the values the pages step through are on a grid of 101 (n * Q15_MAX / 100, rounded down), as every
 * parameter's; the state takes any value in range. Settings are only ever added at the end of a channel's row
 * (`count` grows, up to JIM_EXPRESSION_MAX): a module reads the ones it knows and never minds a larger count.
 *
 * Reading. The core publishes the state before each chunk, so in process() and handle_event() it holds still. `serial`
 * changes (and is never 0) whenever a setting or a shape changed: an instrument keeps a jim_expression_reader in its
 * state and asks jim_expression_changed at the start of handle_event() and of process(): one load and a compare when
 * nothing changed, and the expression applied before the next note when something did:
 *     JIM_EXPRESSION_FOLLOW(&voices, reader.state);    (or jim_drum_env_follow)
 * `shapes` changes (and is never 0) only when the curve or the tuning did, so a setting's change doesn't make the
 * voices take the curve again. In process() a synth does that and nothing more (the call is shallow;
 * process()'s stack is counted): what a change leaves for the voices is theirs at the next control tick, and the news
 * it returns is still there for the next event's own follow. A host without the core (the runner, a test) gives
 * jim/expression_host.h's. In the main loop (draw, idle) a setting is one 16-bit load: always a whole value; a shape
 * is many words, so read `serial`, copy or compare the shape, and read `serial` again: unchanged, it was whole.
 *
 * Asking. `set` asks for one setting; the core checks it (a setting the channel doesn't have: refused, -1; a value
 * out of range: kept within 0..Q15_MAX) and the reducer applies it before the next chunk, in the order asked. 0:
 * asked. From any callback.
 * `set_curve` and `set_tuning` ask for a whole shape, copied from the caller's memory (an isolated module's: its own
 * memory, checked): from the main loop only, and an isolated module from idle() or background() only (as storage's
 * requests); -1 anywhere else, for the drum channel, and for a shape that isn't valid (jim_curve_ok, jim_tuning_ok:
 * the counts, every level and rate in range). The core checks it again, keeps the old one if it fails, and the
 * reducer puts it in the state before a later chunk; the voices that are sounding go on from the same place on the
 * new curve. The module describes the shape beforehand, off the audio path, when its settings change: the core never
 * asks a module about a note.
 * The settings and shapes are saved with the sound and come back with it: a sound loaded changes them as a request
 * does, and the page shows what the state says, never its own copy. */
typedef struct jim_curve jim_curve;   /* jim/dsp/curve.h */
typedef struct jim_tuning jim_tuning; /* jim/dsp/voice.h */
#define JIM_EXPRESSION_MAX 20u           /* settings a channel's expression can ever have */
#define JIM_EXPRESSION_SYNTH_SETTINGS 19u /* the synth channel's (the table above) */
#define JIM_EXPRESSION_DRUM_SETTINGS 4u  /* the drum channel's (JIM_DRUM_ENV_SETTINGS) */
#define JIM_EXPRESSION_OWN 4u            /* the synth channel's first settings: the expression module's own */
typedef struct jim_expression_status {
    volatile uint32_t serial; /* changes with every change of a setting or a shape; never 0 */
    uint8_t channel;          /* 0: the synth channel's; 1: the drum channel's */
    uint8_t count;            /* how many settings the channel's expression has */
    uint16_t shapes;          /* changes with every change of the curve or the tuning; never 0 */
    q15 setting[JIM_EXPRESSION_MAX]; /* 0..Q15_MAX each; those from `count` on are 0 */
    const jim_curve *curve;   /* the synth channel's envelope; null for the drum channel */
    const jim_tuning *tuning; /* the synth channel's tuning; null for the drum channel */
    /* The tempo for a synced setting (the bend glide), the clock's; 0 none (taken as 120 BPM and 4 beats) */
    uint32_t frames_per_tick_q16;
    uint8_t beats_per_bar;
} jim_expression_status;
typedef struct jim_expression_service {
    const jim_expression_status *state;
    int (*set)(const struct jim_expression_service *style, uint32_t setting, int32_t value);
    int (*set_curve)(const struct jim_expression_service *style, const jim_curve *curve);
    int (*set_tuning)(const struct jim_expression_service *style, const jim_tuning *tuning);
} jim_expression_service;
static inline int jim_expression_set(const jim_expression_service *style, uint32_t setting, int32_t value)
{
    return style ? style->set(style, setting, value) : -1;
}
static inline int jim_expression_set_curve(const jim_expression_service *style, const jim_curve *curve)
{
    return style && curve ? style->set_curve(style, curve) : -1;
}
static inline int jim_expression_set_tuning(const jim_expression_service *style, const jim_tuning *tuning)
{
    return style && tuning ? style->set_tuning(style, tuning) : -1;
}
/* An expression's state followed by an instrument's voices (jim/dsp/voice.h): its shapes if they changed, then its
 * settings, then (E352) a synced bend glide at its tempo. The value is jim_voices_follow's: the voices with news. */
#define JIM_EXPRESSION_FOLLOW(vs, st)                                                                                  \
    (jim_voices_shapes((vs), (st)->curve, (st)->tuning, (st)->shapes),                                                 \
     jim_voices_tempo_follow((vs), jim_voices_follow((vs), (st)->setting, (st)->count), (st)->frames_per_tick_q16,       \
                             (st)->beats_per_bar))
/* An instrument's view of its channel's expression, in its state: jim_expression_open at init (with config.expression,
 * which may be null: then nothing ever changes and the instrument plays its own defaults), jim_expression_changed at
 * the start of handle_event() and process(). */
typedef struct jim_expression_reader {
    const jim_expression_status *state;
    uint32_t seen;
} jim_expression_reader;
static inline void jim_expression_open(jim_expression_reader *r, const jim_expression_service *style)
{
    r->state = style ? style->state : 0;
    r->seen = 0;
}
/* 1 if a setting or a shape changed since this was last asked (and the first time): apply `r->state` now. */
static inline int jim_expression_changed(jim_expression_reader *r)
{
    const jim_expression_status *state = r->state;
    if (!state || state->serial == r->seen) {
        return 0;
    }
    r->seen = state->serial;
    return 1;
}

/* The sends (capability "sends"; E357): two stereo buses, each feeding one of the master's send effects (the
 * mixer key's T3 list, "fx send 1" and "fx send 2"), whose sound returns into the mix before the master's own
 * effects. A module adds into a bus what it sends there; the core zeroes the buses at each chunk's start, runs each
 * send effect over its bus once the channels, the tape and the mixer have run, and adds its output to the mix.
 *   lent   inside process() only: 1 while the buses take what is sent (the channels' modules, the multitrack, the
 *          mixer); 0 otherwise (and in the main loop): send nothing then
 *   bus    inside process() only, while lent: [send][side], each the call's `frames` long, or null where that send
 *          has no effect (nothing would hear it). Add with saturation (q31_add_sat); never overwrite
 * Read only but for the buses; there are no requests. Keep `config->sends->state` in your state at init. */
#define JIM_SENDS 2u
typedef struct jim_sends_status {
    uint8_t lent;
    uint8_t padding[3]; /* 0 */
    q31 *bus[JIM_SENDS][2];
} jim_sends_status;
typedef struct jim_sends_service {
    const jim_sends_status *state;
} jim_sends_service;

/* USB out (capability "usb-out"; issue #124): what a computer hears from the unit over USB audio. The master is the
 * core's own stream and the one at start; settings' "usb out" may choose instead a placed module that declares this
 * capability (by its name), whose streams the computer then hears in the master's place. A module chosen is lent the
 * streams in its process(); the core zeroes them at each chunk's start, so what nobody adds is silence.
 *   lent    inside process() only: 1 while this module is chosen and the streams take what it sends; 0 otherwise
 *           (and in the main loop): send nothing then
 *   pairs   the stereo pairs the computer takes now, 1 to JIM_USB_OUT_PAIRS (1: the stereo interface)
 *   stream  inside process() only, while lent: [pair][side], each the call's `frames` long; null at and past `pairs`.
 *           Add with saturation (q31_add_sat, jim_usb_out_add); never overwrite
 * Read only but for the streams; there are no requests. Keep `config->usb_out->state` in your state at init. */
#define JIM_USB_OUT_PAIRS 4u
typedef struct jim_usb_out_status {
    uint8_t lent;
    uint8_t pairs;
    uint8_t padding[2]; /* 0 */
    q31 *stream[JIM_USB_OUT_PAIRS][2];
} jim_usb_out_status;
typedef struct jim_usb_out_service {
    const jim_usb_out_status *state;
} jim_usb_out_service;
/* Inside process(): adds `left`/`right` (`frames` of them, the call's) into pair `pair` while lent; 1 if sent. */
static inline int jim_usb_out_add(const jim_usb_out_status *s, uint32_t pair, const q31 *left, const q31 *right,
                                  uint32_t frames)
{
    if (!s || !s->lent || pair >= s->pairs || pair >= JIM_USB_OUT_PAIRS || !s->stream[pair][0]) {
        return 0;
    }
    q31 *l = s->stream[pair][0], *r = s->stream[pair][1];
    for (uint32_t i = 0; i < frames; i++) {
        l[i] = q31_add_sat(l[i], left[i]);
        r[i] = q31_add_sat(r[i], right[i]);
    }
    return 1;
}

/* MIDI (capability "midi"; ADR 0020, E313): what arrives over USB MIDI, as the core took it, and messages sent out
 * over it. The core plays the notes that arrive (the instrument the keyboard plays, at the velocity sent) and applies
 * a pitch bend to that channel's instrument; this service is for everything else, and for a module that wants to
 * watch what was played.
 *
 * The promise (the owner, 2026-12-09): a note inside JimOS stays JimOS's own event, with MIDI's numbers, translated
 * once at the USB edge with nothing lost. A message on the wire and a jim_midi_message hold the same things, each
 * way:
 *
 *   MIDI on the wire                  kind                    channel  number          value         bend
 *   8n note vel   note off            JIM_MIDI_NOTE_OFF       n        the note        its velocity  0
 *   9n note vel   note on, vel 1-127  JIM_MIDI_NOTE_ON        n        the note        1-127         0
 *   9n note 00    (a note off)        JIM_MIDI_NOTE_OFF       n        the note        0             0
 *   An note p     poly pressure       JIM_MIDI_POLY_PRESSURE  n        the note        0-127         0
 *   Bn c v        controller          JIM_MIDI_CONTROL        n        the controller  0-127         0
 *   Cn p          program change      JIM_MIDI_PROGRAM        n        the program     0             0
 *   Dn p          channel pressure    JIM_MIDI_PRESSURE       n        0               0-127         0
 *   En lsb msb    pitch bend          JIM_MIDI_BEND           n        0               0             -8192..8191
 *   F2 lsb msb    song position       JIM_MIDI_SONG_POSITION  0        0               0             0..16383
 *   F8, FA, FB, FC                    JIM_MIDI_CLOCK, _START, _CONTINUE, _STOP: every other field 0
 *
 * (n: the channel, 0-15: MIDI's channels 1-16. Bend: the 14-bit value less 8192, 0 the centre. Song position: MIDI
 * beats, sixteenth notes, from the song's start.) One thing is folded: a note on with velocity 0 is the note off it
 * means. Not carried either way: system exclusive, MIDI time code, song select, tune request, active sensing and
 * reset.
 *
 * And the notes the core plays from them, the same numbers once more (jim_event): a note on is JIM_EVENT_NOTE_ON
 * with `note` the note (0-127) and `velocity` the velocity (1-127); a note off JIM_EVENT_NOTE_OFF with `note`, and
 * `velocity` the release velocity; a pitch bend JIM_EVENT_BEND with `value` the bend times 4 (-32768..32764: Q15 of
 * the expression's bend range, nothing rounded away); controller 123 (all notes off) ends every note MIDI started.
 * The unit's own keys make the same events, at velocity 100.
 *
 * Per-note expression (MPE; E314). A plain stream is played exactly as above. Once the controller declares an MPE
 * lower zone (the MPE configuration message: registered parameter 6 on channel 1, Bn 65 00, Bn 64 06, Bn 06 mm with
 * n 0 and mm the number of member channels, 1-15; mm 0 ends the zone), `state->mpe` is mm and the member channels
 * (2 .. mm+1: `channel` 1 .. mm) are one note each:
 *   a member channel's note on     JIM_EVENT_NOTE_ON with the id (`value`) the channel, 1-15; then that channel's
 *                                  bend, pressure and controller 74 as they stand, each if one ever arrived on it
 *                                  (JIM_EVENT_EXPRESSION with JIM_EXPRESS_START: the note starts there)
 *   its note off                   JIM_EVENT_NOTE_OFF with the same id
 *   its pitch bend                 JIM_EVENT_EXPRESSION, JIM_EXPRESS_BEND, the id, `value` the bend times 4: Q15
 *                                  of the expression's note bend range (setting 16)
 *   its channel pressure (Dn)      JIM_EXPRESS_PRESSURE, the id, `value` the 7 bits times 258 (0..32766)
 *   its controller 74              JIM_EXPRESS_TIMBRE, the id, `value` the 7 bits times 258
 *   registered parameter 0 on it   the expression's note bend range, in semitones (Bn 65 00, 64 00, 06 semitones);
 *                                  the configuration message itself sets it to 48, as MPE says
 *   the master channel (1)         its notes and its pitch bend as a plain stream's (the whole instrument, the
 *                                  expression's bend range); its channel pressure and controller 74 are every
 *                                  note's: JIM_EVENT_EXPRESSION with id 0 and `note` JIM_NOTE_ALL
 *   poly pressure (An) on any      JIM_EXPRESS_PRESSURE for that note: the id the channel on a member channel, 0
 *   channel, zone or none          and the note's number elsewhere
 * Channels above the zone stay plain. An upper zone (the message on channel 16, mm its member channels counted down
 * from 15) plays the same way: its member channels are notes with their own expression, the id the channel's number
 * (16 - mm .. 15), and channel 16 is its master, as channel 1 is the lower zone's. Both zones may be declared at once,
 * sharing the fourteen channels between the masters (the one declared last keeps its own); their ids never meet. A
 * master's pressure and controller 74 are every note's, the other zone's too. `state->mpe` counts the lower zone's
 * member channels only. Every message is still in the queue as it arrived, whatever the core made of it.
 *
 * What arrives. `state->queue` is a ring of the last messages taken and `state->received` counts every one since
 * start: message n is queue[n % JIM_MIDI_QUEUE]. Every channel is taken (`listen`), the notes and the bends too (the
 * core plays those as well: a module watching them must not play them again into the same instrument). Read it with
 * a jim_midi_reader: jim_midi_open at init, then jim_midi_read until it returns 0, from process(), idle() or
 * background(). Each reader has its own place, so every module sees every message; one that falls JIM_MIDI_QUEUE or
 * more behind (it wasn't called for a while) loses the oldest, and its `lost` counts them. `frame` is where the
 * message is in the core's count of audio frames, the one `state->now` keeps: `now - frame` frames ago. It is the
 * block the core took it in (USB hands messages over in the main loop: that is as exactly as the unit knows).
 *
 * The clock: JIM_MIDI_CLOCK (24 a quarter note), _START, _CONTINUE, _STOP and _SONG_POSITION are delivered and
 * nothing more. The transport doesn't follow them (JimOS's tempo is its own: the transport service's); a module may,
 * by measuring the clocks' frames and asking the transport for a tempo.
 *
 * Sending. `send` asks for one message out over USB MIDI: 0 asked, -1 refused (not one of the kinds above, or song
 * position; a channel, a number or a value out of range; a note on with velocity 0; or too many at once). From any
 * callback. The core carries it out in the main loop, in the order asked. Bounds: JIM_MIDI_SENDS_A_PASS requests a
 * main-loop pass from all modules together, 16 a chunk from the audio path; JIM_MIDI_OUT messages wait at most, and
 * one over that is dropped and counted in `state->dropped`. `state->sent` counts the messages handed to the platform,
 * the unit's own keys' among them (they go out on `send_channel`). With no computer on the cable a message is handed
 * over and goes nowhere.
 *
 * Channels today: the unit takes every channel and its keys send on channel 1 (`send_channel` 0); a module sends on
 * the channel it names. Neither can be changed yet: there is no request for it.
 *
 * Nothing of the state is signalled: a page showing what arrives says `animating`. */
enum {
    JIM_MIDI_NOTE_OFF = 0x8,
    JIM_MIDI_NOTE_ON = 0x9,
    JIM_MIDI_POLY_PRESSURE = 0xA,
    JIM_MIDI_CONTROL = 0xB,
    JIM_MIDI_PROGRAM = 0xC,
    JIM_MIDI_PRESSURE = 0xD,
    JIM_MIDI_BEND = 0xE,
    JIM_MIDI_SONG_POSITION = 0xF2, /* received only */
    JIM_MIDI_CLOCK = 0xF8,
    JIM_MIDI_START = 0xFA,
    JIM_MIDI_CONTINUE = 0xFB,
    JIM_MIDI_STOP = 0xFC,
};
#define JIM_MIDI_QUEUE 64u       /* messages the ring holds (a reader may be JIM_MIDI_QUEUE - 1 behind) */
#define JIM_MIDI_OUT 64u         /* messages that may wait to go out */
#define JIM_MIDI_SENDS_A_PASS 8u /* requests a main-loop pass, all modules together */
typedef struct jim_midi_message {
    uint32_t frame;  /* when it came: `state->now`'s count then (the block it arrived in, where the platform can say) */
    uint8_t kind;    /* JIM_MIDI_* */
    uint8_t channel; /* 0-15 */
    uint8_t number;  /* the note, the controller or the program */
    uint8_t value;   /* the velocity, the controller's value or the pressure, 0-127 */
    int16_t bend;    /* JIM_MIDI_BEND: -8192..8191; JIM_MIDI_SONG_POSITION: 0..16383 */
    uint8_t padding[2]; /* 0 */
} jim_midi_message;
typedef struct jim_midi_status {
    volatile uint32_t received; /* messages taken since start */
    volatile uint32_t now;      /* frames of audio the core has made since start (it wraps after 27 hours) */
    uint32_t sent;              /* messages handed to the platform for USB */
    uint32_t dropped;           /* messages that found the queue out full */
    uint16_t listen;            /* bit n: channel n is taken (0xFFFF: every channel) */
    uint8_t send_channel;       /* the channel the unit's own keys go out on (0: MIDI's channel 1) */
    uint8_t mpe;                /* member channels of the MPE lower zone the controller declared (0: none) */
    jim_midi_message queue[JIM_MIDI_QUEUE];
} jim_midi_status;
typedef struct jim_midi_service {
    const jim_midi_status *state;
    /* One message out: a JIM_MIDI_* kind, the channel (0-15), the number and the value as the table above has them
     * (a bend's -8192..8191 in `value`; 0 for a field the kind doesn't have) */
    int (*send)(const struct jim_midi_service *midi, uint32_t kind, uint32_t channel, uint32_t number, int32_t value);
} jim_midi_service;
static inline int jim_midi_send(const jim_midi_service *midi, uint32_t kind, uint32_t channel, uint32_t number,
                                int32_t value)
{
    return midi ? midi->send(midi, kind, channel, number, value) : -1;
}
static inline int jim_midi_note_on(const jim_midi_service *midi, uint32_t channel, uint32_t note, uint32_t velocity)
{
    return jim_midi_send(midi, JIM_MIDI_NOTE_ON, channel, note, (int32_t)velocity); /* velocity 1-127 */
}
static inline int jim_midi_note_off(const jim_midi_service *midi, uint32_t channel, uint32_t note, uint32_t velocity)
{
    return jim_midi_send(midi, JIM_MIDI_NOTE_OFF, channel, note, (int32_t)velocity); /* the release velocity, or 0 */
}
static inline int jim_midi_control(const jim_midi_service *midi, uint32_t channel, uint32_t controller, uint32_t value)
{
    return jim_midi_send(midi, JIM_MIDI_CONTROL, channel, controller, (int32_t)value);
}
static inline int jim_midi_program(const jim_midi_service *midi, uint32_t channel, uint32_t program)
{
    return jim_midi_send(midi, JIM_MIDI_PROGRAM, channel, program, 0);
}
static inline int jim_midi_bend(const jim_midi_service *midi, uint32_t channel, int32_t bend) /* -8192..8191 */
{
    return jim_midi_send(midi, JIM_MIDI_BEND, channel, 0, bend);
}
static inline int jim_midi_pressure(const jim_midi_service *midi, uint32_t channel, uint32_t pressure)
{
    return jim_midi_send(midi, JIM_MIDI_PRESSURE, channel, 0, (int32_t)pressure);
}
static inline int jim_midi_poly_pressure(const jim_midi_service *midi, uint32_t channel, uint32_t note,
                                         uint32_t pressure)
{
    return jim_midi_send(midi, JIM_MIDI_POLY_PRESSURE, channel, note, (int32_t)pressure);
}
/* JIM_MIDI_CLOCK, _START, _CONTINUE or _STOP */
static inline int jim_midi_realtime(const jim_midi_service *midi, uint32_t kind)
{
    return kind >= JIM_MIDI_CLOCK ? jim_midi_send(midi, kind, 0, 0, 0) : -1;
}
/* A module's place in what arrives, in its state: jim_midi_open at init (config.midi may be null: then nothing ever
 * arrives), jim_midi_read until 0 wherever it reads. */
typedef struct jim_midi_reader {
    const jim_midi_status *state;
    uint32_t next; /* the message it reads next (`received`'s count) */
    uint32_t lost; /* messages it missed, so far */
} jim_midi_reader;
static inline void jim_midi_open(jim_midi_reader *r, const jim_midi_service *midi)
{
    r->state = midi ? midi->state : 0;
    r->next = r->state ? r->state->received : 0u; /* from now on */
    r->lost = 0;
}
/* The next message into `out`: 1, or 0 when there is none. */
static inline int jim_midi_read(jim_midi_reader *r, jim_midi_message *out)
{
    const jim_midi_status *state = r->state;
    while (state) {
        const uint32_t behind = state->received - r->next;
        if (!behind) {
            break;
        }
        if (behind >= JIM_MIDI_QUEUE) { /* too far behind: on to the oldest it can still have */
            r->lost += behind - (JIM_MIDI_QUEUE - 1u);
            r->next += behind - (JIM_MIDI_QUEUE - 1u);
        }
        __asm__ volatile("" ::: "memory");
        *out = state->queue[r->next % JIM_MIDI_QUEUE];
        __asm__ volatile("" ::: "memory");
        if (state->received - r->next < JIM_MIDI_QUEUE) { /* it wasn't written over meanwhile */
            r->next++;
            return 1;
        }
    }
    return 0;
}

typedef struct jim_module_config {
    uint32_t max_frames; /* largest block process() will be asked for */
    void *bulk;          /* the big memory it asked for (bulk_size), zeroed; null if none was asked or none is free */
    uint32_t bulk_bytes; /* how much of it the host gave: possibly less than asked (a tape: a shorter tape) */
    /* Fast memory (L1 on the unit) the module may use only inside idle(), for its main-loop work (an FFT): shared, its
     * contents not kept from one call to the next, null if none. Big memory is slow: SDRAM on the unit, where a heavy
     * burst of the core's own accesses waits behind the panel's video (E101). Copy in, work here, copy out. */
    void *idle_scratch;
    uint32_t idle_scratch_bytes;
    void *audio_scratch;         /* fast memory valid only inside process(): shared, not kept; null if none */
    uint32_t audio_scratch_bytes;
    /* The services (ADR 0020), each null unless the module's manifest declares its capability (in quotes), and on a
     * platform that hasn't it. The unit: */
    const jim_system_service *system;         /* JimOS's version, free memory, the module's own id ("system") */
    const jim_log_service *log;               /* a line into JimOS's log ("log") */
    const jim_storage_service *storage;       /* its own folder of files ("storage") */
    const jim_time_service *time;             /* the date, the time of day, the time since start ("time") */
    const jim_time_set_service *time_set;     /* setting the clock ("time-set") */
    const jim_power_service *power;           /* the battery and USB power ("power") */
    const jim_screen_service *screen;         /* the screen's size, its safe area, its refresh ("screen") */
    const jim_screen_set_service *screen_set; /* setting the safe area ("screen-set") */
    const jim_motion *motion;                 /* the unit's motion ("motion") */
    /* The song and the sound: */
    const jim_transport_service *transport;   /* the tempo, the meter, the position, play and record ("transport") */
    const jim_expression_service *expression; /* its channel's expression ("expression") */
    const jim_midi_service *midi;             /* USB MIDI: what arrives, and messages out ("midi") */
    const jim_input_service *input;           /* the input channel ("input") */
    const jim_output_service *output;         /* the speaker, the output jack, the volume, the master's level ("output") */
    const jim_radio_service *radio;           /* the FM receiver ("radio") */
    const jim_samples *samples;               /* the sample library ("samples") */
    const jim_levels_service *levels;         /* the live sound's and each tape track's level ("levels") */
    const jim_sends_service *sends;           /* the two send buses to the master's send effects ("sends") */
    const jim_tracks_service *tracks;         /* the multitrack's tracks ("tracks") */
    const jim_album_service *album;           /* a recorder's ring over a long recording ("album") */
    const jim_usb_out_service *usb_out;       /* what a computer hears over USB audio, when chosen ("usb-out") */
    const jim_history_service *history;       /* its own steps for the undo ("history") */
} jim_module_config;

/* A factory preset in a module's descriptor (the sound browser's). */
typedef struct jim_module_preset {
    const char *name;            /* at most JIM_NAME_MAX characters */
    q15 values[8];               /* JIM_PARAM_COUNT */
    const void *state;           /* for load(), or null: init's */
    uint32_t state_bytes;
} jim_module_preset;

/* The controls of the page a module shows now (`controls`), for the host's labels and help. */
typedef struct jim_controls {
    const jim_param_info *params; /* JIM_PARAM_COUNT */
    const char *const *taps;      /* JIM_TAP_COUNT */
    uint32_t endless;
    const char *const *help;      /* JIM_HELP_LINES */
    const jim_key_help *key_help;
} jim_controls;

/* A setting, one of a few named choices, that isn't played (how long the tape's reels run down). The
 * module keeps its value in its state (so its save and load keep it); the settings page lists each loaded module with
 * settings, shows each one's choice (`setting`) and sends a change (white turned) as JIM_EVENT_SETTING, a white
 * press as JIM_EVENT_SETTING_PRESS. An action is a setting whose choices are what it shows (ready, done...): it ignores
 * the turn and starts on the press. */
#define JIM_SETTINGS_MAX 8u
/* setting()'s answer with this bit too: the setting is at work (an action running, the tape's bounce): the settings
 * page shows its row loading, the UI kit's spinner beside it (JIM_UI_MARK_BUSY), until the bit goes. */
#define JIM_SETTING_BUSY 0x80000000u
/* setting()'s answer with this bit too: the setting is an action, done by a white press (the tape's "bounce stems",
 * "erase tape"): the settings page shows the white click's icon on its row while it is selected (JIM_UI_MARK_CLICK),
 * as help does for a click. */
#define JIM_SETTING_ACTION 0x40000000u
typedef struct jim_setting_info {
    const char *name;            /* at most JIM_NAME_MAX characters; null ends the list */
    const char *const *choices;  /* the choices' names, null-terminated, at most JIM_NAME_MAX characters each */
} jim_setting_info;

struct jim_canvas; /* jim/gfx.h: only a module that draws includes it */

typedef struct jim_module {
    uint32_t abi_version;
    uint32_t kind;             /* jim_module_kind */
    const char *id;            /* reverse-DNS, stable forever: "org.jimos.gears" */
    const char *name;          /* shown on screen */
    uint32_t state_size;       /* bytes the host must provide. The host may move the state between process() calls
                                * (into fast memory: ADR 0013), so it holds no pointers into itself; one that does
                                * stays where it is */
    uint32_t state_align;      /* power of two */
    uint32_t bulk_size;        /* big memory it would like (SDRAM on the unit, slow; 0: none): config.bulk */
    uint32_t keys;             /* the keys it wants (JIM_MKEY_BIT mask) while its mode is on screen */
    uint32_t endless;          /* parameters that are endless (bit p): turns arrive as JIM_EVENT_TURN, no bar shown */
    /* An effect's parameters on the effects list, one per encoder but orange (which scrolls every list): [0] blue,
     * [1] green, [2] white. Each the parameter's number + 1, or 0
     * for none. The list shows each as a small bar in its encoder's colour, and that encoder turns it. Nearly always an
     * effect lists its dry/wet (the drive and the EQ list only their mix, on white); a module may list any parameter,
     * or none. */
    uint8_t listed[3];
    jim_param_info params[JIM_PARAM_COUNT]; /* 0-3 the encoders, 4-7 shift + the encoders */
    const char *taps[JIM_TAP_COUNT];        /* what pressing an encoder does (4-7: with shift), at most 12 characters;
                                             * null: nothing (no event is sent) */
    const char *help[JIM_HELP_LINES]; /* notes on anything help doesn't show from params, taps and key_help; null:
                                       * unused */
    /* What its keys do (those in `keys`), in the order help shows them; ends at an entry with neither text; null:
     * none. */
    const jim_key_help *key_help;
    uint8_t tracks;                     /* a multitrack's mono tracks (the tracks service's `count`), up to
                                         * JIM_TRACKS_MAX; 0 for every other kind */
    uint8_t preset_count;
    uint16_t state_version;             /* what save() writes; load() is told the version it reads */
    const jim_module_preset *presets;   /* factory presets */
    /* A parameter that is a choice (a play mode, a shape): `choices[p]` its names, null-terminated, each at most
     * JIM_NAME_MAX characters; null: continuous. The host steps one choice a detent, shows its name, and sends
     * i * Q15_MAX / (n - 1) for the i-th of n. */
    const char *const *choices[JIM_PARAM_COUNT];

    /* state points at state_size zeroed bytes, aligned to state_align. */
    void (*init)(void *state, const jim_module_config *config);
    void (*handle_event)(void *state, const jim_event *event);
    void (*process)(void *state, const q31 *in_left, const q31 *in_right, q31 *out_left, q31 *out_right,
                    uint32_t frames);
    /* Optional (null: the core draws its standard screen from params): the module's own screen, drawn with the UI
     * kit into `canvas` (a struct jim_canvas). Called from the main loop, never the audio path; reads state only.
     * The style and the budget: docs/drawing.md (line widths, colours, motion; under about 15 ms a frame).
     * Called once a frame with the whole screen (issue #31, E164): draw everything you show, in screen
     * coordinates; the core decides how it reaches the panel. Draw only through the drawing calls (jim/gfx.h, the UI
     * kit): the canvas may hold no pixels (the core writes the calls down and plays them later), so never write
     * `canvas->pixels`; a picture you keep goes on screen with jim_image. */
    void (*draw)(const void *state, const struct jim_canvas *canvas);
    /* Optional: nonzero while its screen moves by itself (a tape rolling): the host redraws it every frame (at most 30
     * a second, the frame clock) while it is on screen, and once more when it stops saying so: the frame that shows
     * what it came to rest at (a meter at zero, a transport stopped at its end). Main loop only; reads state only. */
    int (*animating)(const void *state);
    /* Optional: the module's main-loop work for its screen (an analyser's FFT), called once before each
     * frame of its screen is drawn, with its state writable. process() may interrupt it (on the unit the audio path
     * is an interrupt), so state shared with process() is handed over the way a ring is: process() writes, idle()
     * reads behind it. Never called from the audio path; may take a while (it is main-loop time), not forever. */
    void (*idle)(void *state);

    /* All optional from here (ADR 0009). */
    /* Presets: what the host's values don't hold (a kit, slice points), 0 for nothing; main loop, reads state as draw
     * does; 0 while recording. load: 0, or -1 to refuse; only on a state outside the audio graph, after init (or, for a
     * multitrack and a mixer, its live state from the audio path: JIM_MODULE_MULTITRACK above). `in` is 8-byte aligned,
     * so load may read it as its own struct. */
    uint32_t (*save)(const void *state, void *out, uint32_t max);
    int (*load)(void *state, const void *in, uint32_t bytes, uint16_t version);
    /* How many bytes at bulk's start hold its sample (16-bit mono, 44.1 kHz, little-endian). The host keeps samples in
     * a library apart from sounds: it saves a new recording there and fills bulk from it before load. */
    uint32_t (*bulk_used)(const void *state);
    /* JIM_MODULE_NOTE: once a chunk, before its channel's source: up to `max` (JIM_NOTES_MAX) events sorted by
     * `frame`, each an offset into the chunk. Notes played reach it through handle_event. */
    uint32_t (*notes)(void *state, uint32_t frames, jim_event *out, uint32_t max);
    /* JIM_MODULE_MODULATOR: advance `frames`, return the offset (-Q15_MAX..Q15_MAX, depth applied). Its params 2 and
     * 3 belong to the host: the target (slot, parameter), drawn and kept by it. */
    q15 (*modulate)(void *state, uint32_t frames);
    /* The controls of the page shown now (a sampler's sampling page); null: the descriptor's. Main loop. */
    const jim_controls *(*controls)(const void *state);
    /* Every main-loop pass, screen shown or not (a recorder writing to storage); short. */
    void (*background)(void *state);
    /* While recording, how many bytes at bulk's start hold the recording so far (written before this grows past them;
     * 0 when not recording): the album saved as it records. The host streams them to storage as they come. A
     * JIM_MODULE_RECORDER's. Main loop. */
    uint32_t (*bulk_recording)(const void *state);
    /* A recorder with a ring (the album service): the frame it will play next (its playhead, playing or not), for the host
     * to bring that part of the recording into the ring ahead of it. Main loop. */
    uint32_t (*bulk_wanted)(const void *state);
    /* Its settings (up to JIM_SETTINGS_MAX, ending at a null name), or null; and the choice each has now (main loop,
     * reads state as draw does). */
    const jim_setting_info *settings;
    uint32_t (*setting)(const void *state, uint32_t index); /* the choice, | JIM_SETTING_BUSY while at work */
    /* The core's standard page, for a module without draw(), is the UI kit's blocks, one an encoder
     * (issue #30, "Blocks"). Both optional; main loop only, reading state as draw() does, in its style and
     * budget (docs/drawing.md). */
    /* A picture in the page's top half, x0..x1, y0..y1 (screen coordinates): the encoders' blocks go below it (the
     * shift layer's while shift is held). Null: no picture; the encoders' blocks on top, the shift layer's below.
     * With `animating`, redrawn every frame while it says so. */
    void (*visual)(const void *state, const struct jim_canvas *canvas, int x0, int y0, int x1, int y1);
    /* A parameter as its block shows it: its value in words into `text` (at most `max` bytes with the 0: "0.9 hz",
     * "1/4"), returning where its gauge stands, 0-1000, or -1 for none; -2 (or null): the host's way (the value 0-100,
     * or the choice's name). An endless parameter keeps no value in the host: this is how its block shows one. */
    int (*show)(const void *state, uint32_t param, char *text, uint32_t max);
} jim_module;

#endif
