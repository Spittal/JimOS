/*
 * Sounds (docs/plans/m5-presets.md): a channel's whole setup, its source and its insert effects, each with its values
 * and its own state, and the JimOS sound file that holds one (.jsnd). Inside core/os.
 *
 * The file: all integers little-endian, every chunk padded to 4 bytes.
 *
 *   header  "JSND", u16 format (1), u16 flags (0), u32 bytes after the header, u32 CRC-32 of those bytes
 *   chunk   4-char tag, u32 length, data, padding
 *     NAME  the sound's name: 1-12 printable ASCII characters
 *     CHAN  u8: 0 synth, 1 drum
 *     MODL  one per module, in place order: u8 place (0 the source, 1..8 its effects), u8 id length, the id,
 *           u16 the module's state version, u8 value count (8), the values as q15 (i16; -1: the host keeps none),
 *           u8 sample path length, the sample's path on the drive (0: none; at most 96: "samples/sample 01.wav",
 *           "content/audio/drum/kick.raw"; the owner: samples live apart from sounds, a sound only names one;
 *           E139), u32 state length, the state (what the module's save() wrote)
 *           then u8 1 if the player turned it off (white's click)
 *     MODU  a modulator (2026-12-04), in the list's order: as MODL (`place` its row, 0..7), then u8 off, i8 its
 *           target's place in this sound (0 the source, 1..8 an effect; -1 none), i8 the target's parameter (-1 none),
 *           i8 the target's unit (-1: this sound's; a unit: that unit's place, as the master's modulators may)
 *     VOIC  the synth channel's expression (T2, ADR 0009; optional): u8 count (8), its first eight settings as q15
 *           (i16). E292: the first four are the expression page's own knobs; a file with no CURV is from before the
 *           envelope was a curve, and its curve is the classic one of those four (jim_curve_classic).
 *     VOI2  its settings from the ninth on (E293; optional): u8 count (1..8), the settings as q15 (i16). Without it
 *           they are at their defaults.
 *     VOI3  its settings from the seventeenth on (E314; optional, after a VOI2 of eight): u8 count (1..4), the
 *           settings as q15 (i16). Without it they are at their defaults; a JimOS from before E314 skips it and
 *           reads the rest of the sound as it always did.
 *     CURV  the envelope's curve (E292, jim/dsp/curve.h; optional): u8 held, u8 released, u8 loop, then for each
 *           segment u8 kind, i32 target, i32 rate. One that isn't valid (jim_curve_ok) makes the file malformed.
 *     TUNE  the tuning (E293, jim/dsp/voice.h's jim_tuning; optional): twelve i16 offsets, i16 reference, in tenths
 *           of a cent. Without it: equal temperament.
 *     DENV  the dynamic envelope (drum mode's T2, E163; optional): u8 count (4), the settings as q15 (i16), in
 *           jim/dsp/drum_env.h's order (attack, middle, release, region)
 *     EXPR  the channel's expression module (T2, E335; optional): u8 id length, its id. Without it (a sound from
 *           before, a factory preset) the channel keeps the expression module it has; a JimOS from before skips it.
 *
 * Unknown chunks are skipped, so an older JimOS reads a newer file's known parts; a newer format number is refused.
 * Encoding and decoding are pure functions of buffers: the host tests them byte for byte (tests/test_sound_format.c).
 */
#ifndef JIM_OS_SOUND_H
#define JIM_OS_SOUND_H

#include <stdint.h>

#include "jim/dsp/voice.h" /* the expression's shapes */
#include "jim/module.h"
#include "jim/os.h"

/* Main-loop buffers off L1 (the core's state there is nearly full, E88): in SDRAM on the unit, NOLOAD and not zeroed,
 * so only for what is written before it is read. */
#if defined(__bfin__)
#define JIM_OS_SLOW __attribute__((section(".sdram")))
#else
#define JIM_OS_SLOW
#endif

#define JIM_SOUND_FORMAT 1u
#define JIM_SOUND_MAX 4096u    /* a whole sound file, at most (2048 until the endless sequencer's chords, 2026-12-03) */
#define JIM_STATE_MAX 1024u    /* one module's state, at most (a drum kit: 384; endless with 128 steps of 4-note chords: 641) */
#define JIM_SOUND_ID_MAX 48u   /* a module's id, with its terminator */
#define JIM_SAMPLE_NAME_MAX (JIM_SAMPLE_PATH_MAX + 1u) /* a sample's path on the drive, with its terminator (E139) */
#define JIM_SOUND_MODULES (1u + JIM_CHAIN_MAX)
#define JIM_SOUND_NO_VALUE (-1) /* a parameter the host keeps no value for (unnamed, or endless) */

enum { JIM_SOUND_SYNTH = 0, JIM_SOUND_DRUM = 1 };

/* Why a file was refused (jim_sound_decode). */
enum {
    JIM_SOUND_OK = 0,
    JIM_SOUND_NOT_A_SOUND = -1, /* no "JSND" */
    JIM_SOUND_TRUNCATED = -2,   /* shorter than it says */
    JIM_SOUND_CORRUPT = -3,     /* the CRC doesn't match */
    JIM_SOUND_NEWER = -4,       /* made by a newer JimOS */
    JIM_SOUND_MALFORMED = -5,   /* a chunk or a field out of bounds, or a required chunk missing */
};

typedef struct jim_sound_module {
    uint8_t place;
    char id[JIM_SOUND_ID_MAX];
    uint16_t state_version;
    int16_t values[JIM_PARAM_COUNT]; /* q15, or JIM_SOUND_NO_VALUE */
    char sample[JIM_SAMPLE_NAME_MAX]; /* its path, "": none */
    uint32_t state_bytes;
    uint8_t off;                      /* the player turned it off (an effect's or a modulator's white click) */
    int8_t target_place, target_param; /* a modulator's target in this sound; -1: none */
    int8_t target_unit;                /* -1: in this sound; else that unit's place (the master's modulators) */
    uint8_t state[JIM_STATE_MAX];
} jim_sound_module;

typedef struct jim_sound {
    char name[JIM_NAME_MAX + 1u];
    uint8_t channel; /* JIM_SOUND_SYNTH or JIM_SOUND_DRUM */
    uint8_t count;   /* modules: the source first */
    uint8_t has_voice;                /* the voice bank is kept with the sound (a source playing the shared voice) */
    uint8_t voice_count;              /* how many of its settings the file had (8: VOIC alone); encoding writes them all */
    int16_t voice[JIM_EXPRESSION_MAX]; /* its settings, q15 (jim/dsp/voice.h's order) */
    uint8_t has_curve, has_tuning;    /* E292: the expression's shapes kept with it (a file from before has neither) */
    jim_curve curve;
    jim_tuning tuning;
    uint8_t has_drum_env;             /* E163: the dynamic envelope is kept with the sound (a drum) */
    int16_t drum_env[4];              /* its settings, q15 (jim/dsp/drum_env.h's order) */
    char expression[JIM_SOUND_ID_MAX]; /* E335: the expression module's id (T2), "": none named (the channel's kept) */
    jim_sound_module modules[JIM_SOUND_MODULES];
    uint8_t mod_count;                     /* modulators (2026-12-04), in their list's order */
    jim_sound_module mods[JIM_MODS_MAX];
} jim_sound;

/* The file for `sound`: its length, or -1 if it doesn't fit in `max` or a field is out of range. */
int32_t jim_sound_encode(const jim_sound *sound, uint8_t *out, uint32_t max);
/* Reads a file into `sound`: JIM_SOUND_OK or a reason above. */
int jim_sound_decode(jim_sound *sound, const uint8_t *in, uint32_t bytes);
/* CRC-32 (IEEE, as zip and PNG), for the header and tests. */
uint32_t jim_sound_crc32(const uint8_t *p, uint32_t bytes);

/* A sound from a module's factory preset (`preset` null: "init", the module's initial values and no state). E335: for
 * an instrument that plays by the channel's expression, the expression's settings at their start (a preset is loaded
 * whole: the owner, 2026-12-10), naming no expression module (the channel keeps its own). */
void jim_sound_from_preset(jim_sound *sound, uint8_t channel, const jim_module *module, const jim_module_preset *preset);

/* What a channel holds now (main loop): its source and effects, its modulators and their targets, their values and what each one's save() writes, and
 * the sample each holds (bulk_used() > 0) by name: written to the library first if it changed since it was loaded
 * (jim_os_slot_sample_changed). 0, or -1 if the channel has no source. */
int jim_sound_capture(jim_unit channel, jim_sound *sound);
/* A unit's chain alone (its effects, places 1.., and its modulators), appended to `sound` after its `count` modules:
 * the master's, which has no source (live.c). */
void jim_sound_capture_chain(jim_unit unit, jim_sound *sound);
/* The chain of `sound` from its module `first` on, and its modulators, replacing the unit's. */
void jim_sound_apply_chain(jim_unit unit, const jim_sound *sound, unsigned first);
/* One place's module into `m` (its id, values, state, sample, off): what capture does for each. */
void jim_sound_capture_place(jim_unit unit, unsigned place, const jim_module *mod, jim_sound_module *m);
/* Makes the channel hold `sound`: the source (from the channel's instruments); its expression module if it names one
 * that is installed (E335), and its expression's settings and shapes; then, if the sound has effects, they
 * replace the channel's, in order (from the effects catalogue), each loaded and given its values. A sound with none
 * and no modulators
 * (every factory preset) leaves the channel's effects and modulators alone (docs/plans/m5-presets.md), unless `exact` (sounds 1-8:
 * each keeps its own effects, none included). An effect not installed is left out, with a log line.
 * 0, or -1 if the source isn't installed or was refused (the channel is unchanged). */
int jim_sound_apply(jim_unit channel, const jim_sound *sound, int exact);

#endif
