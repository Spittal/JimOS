/*
 * The setup kept across restarts (live.h). Main loop only: JIM_COLD throughout.
 *
 * The file, live/setup: "JLIV", u8 version (LIVE_VERSION), then records in this order, then u32 CRC-32 of everything
 * before it.
 *   'T' u16 the tempo asked for (BPM x100), u8 beats a bar, u8 the groove's type, i8 its amount: the transport's, the
 *       core's to keep whatever fills the clock's place (issue #87). First, so a place restored after it (the tape's
 *       speed) asks for its rate on top of the tempo, not before it (a tempo set puts the rate back to 1)
 *   'C' u8 channel (0 synth, 1 drum), u32 length, the channel's eight sounds (jim_sounds_export)
 *   'P' u8 unit, u8 place, u8 marks, u32 length, a one-module sound file of what the place holds (0: empty). The
 *       marks: bit 0, a note effect is on; bit 1 (P_EMPTIED), with length 0: the owner emptied the place (a list's
 *       "none"), which a start leaves empty. Length 0 without it: never filled, a fresh load (the first of its kind)
 *   'F' u8 unit, u8 place, u8 id length, the id of the module that fills a fixed place the setup keeps no settings
 *       of (the recorder, the input); none when the place is empty
 *   'M' u32 length, the master's chain as a sound file: a placeholder module "master" first, then its effects and its
 *       modulators (jim_sound_capture_chain)
 *   'O' u8 channel, u8 sound, u8 user, u8 id length, the engine's id, u8 name length, the preset's name: where a sound
 *       came from (the browser's dot)
 *   'S' four u16, little-endian: the mute scenes (E358), each a mask of tape tracks
 *   'N' u8 which master snapshot is in use (0 M1, 1 M2), u32 length, the other's chain as a sound file (E359)
 *   'R' u8 the radio's de-emphasis, microseconds (50 or 75; issue #66): the core's, whatever input is chosen
 *   'W' u8 mode: the mode on screen (jim_os_mode_now), put back at the start (the start screen, splash.h). A mode
 *       change alone isn't saved (a write at each press of a mode key); it goes with the next save, and the power
 *       switch's.
 * Which module fills each fixed place is the setup's to say (the owner, 2026-12-12: "the saved setup decides which
 * module fills a fixed place; the list's order matters on the very first start only"): jim_live_names, read by
 * modules.c before it fills them, and jim_live_emptied, which places the owner chose to leave empty. A channel's source is its sound in play's first module ('C'); the tape, the mixer,
 * the clock and each channel's expression page are 'P' records; the recorder and the input are 'F' records.
 * One version: a file of any other is not read (the unit starts fresh), and a record this version doesn't have ends
 * the reading. The number is 1 and nothing older is read (the owner, 2026-12-12: no format history in beta software).
 */
#include "live.h"
#include "modules.h"

#include "audio.h"
#include "browser.h"
#include "bytes.h"
#include "jim/gfx.h"
#include "jim/hal.h"
#include "jim/store.h"
#include "services.h"
#include "sound.h"
#include "state.h"

#define LIVE_DIR "live"
#define LIVE_FILE "setup"
#define LIVE_VERSION 1u /* the one version: the records in the order above; any other number starts fresh */
#define LIVE_MAX                                                                                                       \
    (2u * (1u + JIM_SOUNDS * (2u + JIM_SOUND_MAX)) + 10u * (12u + JIM_SOUND_MAX) + 2048u + 6u + JIM_SOUND_MAX +       \
     6u + 2u) /* the last: the transport's 'T', the radio's 'R' */
#define CHECK_MS 2000u  /* how often the setup is looked at */
#define SETTLE_MS 4000u /* a change saved once it has stayed this long */
#define P_ON 1u         /* a 'P' record's marks: a note effect is on */
#define P_EMPTIED 2u    /* and: the place is empty because the owner chose none */

static uint8_t file[LIVE_MAX] MAIN_LOOP_DATA;
static uint8_t scratch[JIM_STATE_MAX] MAIN_LOOP_DATA;
static jim_sound one MAIN_LOOP_DATA;
/* E359: the master snapshot not in use (M1 or M2) as a sound file, and a file being made; 0 bytes: none yet */
static uint8_t other_master[JIM_SOUND_MAX] MAIN_LOOP_DATA;
static uint8_t master_file[JIM_SOUND_MAX] MAIN_LOOP_DATA;
static uint32_t other_bytes MAIN_LOOP_DATA;

/* The master's chain into `one`: a placeholder module "master" first (its format asks for one), then its effects and
 * its modulators. */
JIM_COLD static void master_capture(void)
{
    jim_str_copy(one.name, (int)sizeof one.name, "master");
    one.channel = 0;
    one.has_voice = 0;
    one.has_drum_env = 0;
    one.count = 1;
    jim_sound_module *m = &one.modules[0];
    m->place = 0;
    jim_str_copy(m->id, (int)JIM_SOUND_ID_MAX, "master");
    m->state_version = 0;
    for (unsigned p = 0; p < JIM_PARAM_COUNT; p++) {
        m->values[p] = JIM_SOUND_NO_VALUE;
    }
    m->sample[0] = 0;
    m->state_bytes = 0;
    m->off = 0;
    m->target_place = m->target_param = m->target_unit = -1;
    jim_sound_capture_chain(JIM_UNIT_MASTER, &one);
}

/* L1: small, zeroed at start. */
static struct {
    uint8_t restored, baseline, saved_mode; /* saved_mode: the mode in the file (the 'W' record) */
    uint8_t master_now; /* E359: 0 M1, 1 M2 in use. baseline: the next check takes the signature as saved (loads land
                         * a pass later) */
    uint8_t held;  /* the file is in `file`, read and checked (held_file); a save makes another there */
    uint8_t saved; /* saved since the start: the file names what fills each fixed place */
    uint16_t emptied; /* the kept places (a bit each, in `places`' order) the owner emptied: a list's "none" */
    uint32_t bytes; /* the held file's */
    uint32_t next_check, saved_sig, seen_sig, seen_at;
} live;

/* The places kept beside the sounds: each channel's note effect, the clock, the mixer and the tape (its settings),
 * the master module (E300), each channel's expression page (E283) and the master's two send effects (E357). */
static const struct {
    uint8_t unit, place;
} places[] = { { JIM_UNIT_SYNTH, JIM_NOTE_PLACE }, { JIM_UNIT_DRUM, JIM_NOTE_PLACE }, { JIM_UNIT_CLOCK, 0 },
               { JIM_UNIT_MIXER, 0 },          { JIM_UNIT_TAPE, 0 },           { JIM_UNIT_MASTER, 0 },
               { JIM_UNIT_SYNTH, JIM_STYLE_PLACE }, { JIM_UNIT_DRUM, JIM_STYLE_PLACE },
               { JIM_UNIT_MASTER, JIM_SEND_PLACE }, { JIM_UNIT_MASTER, JIM_SEND_PLACE + 1u } };
#define PLACE_COUNT (sizeof places / sizeof places[0])

/* The fixed places the setup names a module for and keeps nothing else of ('F'). */
static const uint8_t named_only[] = { JIM_UNIT_RECORDER, JIM_UNIT_INPUT };
#define NAMED_ONLY (sizeof named_only / sizeof named_only[0])
/* Every fixed place filled at start with a module of its kind (modules.c's apply_defaults): the setup names each. */
static const struct {
    uint8_t unit, place;
} fixed[] = { { JIM_UNIT_TAPE, 0 },  { JIM_UNIT_MIXER, 0 },    { JIM_UNIT_SYNTH, 0 }, { JIM_UNIT_DRUM, 0 },
              { JIM_UNIT_CLOCK, 0 }, { JIM_UNIT_RECORDER, 0 }, { JIM_UNIT_INPUT, 0 },
              { JIM_UNIT_SYNTH, JIM_STYLE_PLACE }, { JIM_UNIT_DRUM, JIM_STYLE_PLACE }, { JIM_UNIT_MASTER, 0 } };
#define FIXED_COUNT (sizeof fixed / sizeof fixed[0])

JIM_COLD static uint32_t mix(uint32_t h, const void *p, uint32_t n)
{
    const uint8_t *b = p;
    for (uint32_t i = 0; i < n; i++) {
        h = (h ^ b[i]) * 0x01000193u;
    }
    return h;
}

/* One place into the signature: its module, values, off and what its save() writes. */
JIM_COLD static uint32_t mix_place(uint32_t h, jim_unit unit, unsigned place)
{
    const jim_module *m = jim_os_slot_module(unit, place);
    h = mix(h, &m, sizeof m);
    if (!m) {
        return h;
    }
    const uint16_t *v = jim_audio_values(unit, place);
    if (v) {
        h = mix(h, v, JIM_PARAM_COUNT * sizeof *v);
    }
    const int off = jim_os_is_off(unit, place);
    h = mix(h, &off, sizeof off);
    const void *state = jim_audio_slot_state(unit, place);
    const uint32_t n = m->save && state ? jim_module_call_save(m, state, scratch, sizeof scratch) : 0u;
    h = mix(h, scratch, n <= sizeof scratch ? n : 0u);
    const uint32_t used = m->bulk_used && state ? jim_module_call_bulk_used(m, state) : 0u; /* a new recording's length */
    return mix(h, &used, sizeof used);
}

JIM_COLD static uint32_t length_of(const char *s)
{
    uint32_t n = 0;
    while (s && s[n]) {
        n++;
    }
    return n;
}

/* A unit's places from `from` to its chain's end, its modulators, their targets and order. */
JIM_COLD static uint32_t mix_chain(uint32_t h, jim_unit unit, unsigned from)
{
    const unsigned length = jim_os_chain_length(unit);
    for (unsigned p = from; p <= length; p++) {
        h = mix_place(h, unit, p);
    }
    for (unsigned k = 0; k < JIM_MODS_MAX; k++) {
        h = mix_place(h, unit, JIM_MOD_PLACE + k);
        jim_unit target = JIM_UNIT_SYNTH;
        unsigned at = 0;
        int param = -1;
        (void)jim_os_route_of(unit, k, &target, &at, &param);
        const int route[3] = { (int)target, (int)at, param };
        h = mix(h, route, sizeof route);
    }
    uint8_t order[JIM_MODS_MAX];
    jim_os_mod_order(unit, order, 0);
    return mix(h, order, sizeof order);
}

/* What the file would hold, cheaply (no sound files made, no samples summed): when it changes, there is something to
 * save. */
/* The signature's parts, for the log: which one moved (a setup saved again and again with nothing touched). */
enum { PART_SOUNDS, PART_SYNTH, PART_DRUM, PART_PLACES, PART_MASTER = PART_PLACES + 10, PART_ORIGINS, PARTS };
static uint32_t parts[PARTS] MAIN_LOOP_DATA;
_Static_assert(PART_MASTER - PART_PLACES == PLACE_COUNT, "a part for each place kept");

JIM_COLD static uint32_t signature(void)
{
    uint32_t part[PARTS];
    const uint32_t generation = jim_sounds_generation();
    part[PART_SOUNDS] = mix(0x811C9DC5u, &generation, sizeof generation);
    for (unsigned c = 0; c < 2u; c++) {
        const jim_unit unit = c ? JIM_UNIT_DRUM : JIM_UNIT_SYNTH;
        const int now = jim_sounds_current(unit);
        uint32_t h = mix(0x811C9DC5u, &now, sizeof now);
        h = mix_chain(h, unit, 0u);
        int16_t voice[JIM_EXPRESSION_MAX];
        static jim_play_shapes shapes MAIN_LOOP_DATA; /* E292: its curve and tuning (big: not on the stack) */
        jim_os_voice_bank(unit, voice, &shapes.curve, &shapes.tuning);
        h = mix(h, voice, sizeof voice);
        if (unit == JIM_UNIT_SYNTH) {
            h = mix(h, &shapes, sizeof shapes);
        }
        if (unit == JIM_UNIT_DRUM) { /* E163: drum mode's T2 */
            int16_t drum_env[4];
            jim_os_drum_env(drum_env);
            h = mix(h, drum_env, sizeof drum_env);
        }
        part[PART_SYNTH + c] = h;
    }
    for (unsigned i = 0; i < PLACE_COUNT; i++) {
        uint32_t h = mix_place(0x811C9DC5u, (jim_unit)places[i].unit, places[i].place);
        const int on = places[i].place == JIM_NOTE_PLACE && jim_os_note_is_on((jim_unit)places[i].unit);
        part[PART_PLACES + i] = mix(h, &on, sizeof on);
    }
    part[PART_MASTER] = mix_chain(0x811C9DC5u, JIM_UNIT_MASTER, 1u);
    uint32_t h = 0x811C9DC5u;
    for (unsigned c = 0; c < 2u; c++) { /* where the sound in play came from */
        const jim_unit unit = c ? JIM_UNIT_DRUM : JIM_UNIT_SYNTH;
        const char *id = 0, *name = 0;
        int user = 0;
        if (jim_sounds_origin(unit, jim_sounds_current(unit), &id, &user, &name) == 0) {
            h = mix(h, id, length_of(id));
            h = mix(h, name, length_of(name));
            h = mix(h, &user, sizeof user);
        }
    }
    uint16_t scenes[JIM_OS_SCENES]; /* E358: the mute scenes, with the origins */
    jim_os_scenes(scenes);
    h = mix(h, scenes, sizeof scenes);
    for (unsigned i = 0; i < NAMED_ONLY; i++) { /* which module fills the recorder's place and the input's */
        const jim_module *m = jim_os_slot_module((jim_unit)named_only[i], 0);
        h = mix(h, &m, sizeof m);
    }
    for (unsigned i = 0; i < PLACE_COUNT; i++) { /* a place filled since is no longer one the owner emptied */
        if (jim_os_slot_module((jim_unit)places[i].unit, places[i].place)) {
            live.emptied &= (uint16_t)~(1u << i);
        }
    }
    h = mix(h, &live.emptied, sizeof live.emptied);
    const uint8_t transport[5] = { (uint8_t)jim_service_transport.tempo_x100,
                                   (uint8_t)(jim_service_transport.tempo_x100 >> 8),
                                   jim_service_transport.clock.beats_per_bar, jim_service_transport.groove.type,
                                   (uint8_t)jim_service_transport.groove.amount }; /* issue #87 */
    h = mix(h, transport, sizeof transport);
    h = mix(h, &jim_service_radio.deemphasis, 1u); /* issue #66 */
    h = mix(h, &live.master_now, 1u); /* E359: the master snapshot in use, and the other */
    h = mix(h, other_master, other_bytes);
    part[PART_ORIGINS] = h;
    char line[48];
    jim_str_copy(line, sizeof line, "changed:");
    int moved = 0;
    for (unsigned i = 0; i < PARTS; i++) {
        if (part[i] != parts[i] && live.restored) {
            char n[4];
            jim_decimal(n, (int32_t)i);
            jim_str_append(line, sizeof line, " ");
            jim_str_append(line, sizeof line, n);
            moved = 1;
        }
        parts[i] = part[i];
    }
    if (moved) {
        jim_hal_log(JIM_LOG_DEBUG, "live", line);
    }
    return mix(0x811C9DC5u, part, sizeof part);
}

/* The file, made now: its length, or -1. */
JIM_COLD static int32_t make(void)
{
    uint32_t at = 0;
    file[at++] = 'J', file[at++] = 'L', file[at++] = 'I', file[at++] = 'V';
    file[at++] = LIVE_VERSION;
    file[at++] = 'T'; /* the transport: the tempo, the meter, the groove */
    file[at++] = (uint8_t)jim_service_transport.tempo_x100;
    file[at++] = (uint8_t)(jim_service_transport.tempo_x100 >> 8);
    file[at++] = jim_service_transport.clock.beats_per_bar;
    file[at++] = jim_service_transport.groove.type;
    file[at++] = (uint8_t)jim_service_transport.groove.amount;
    for (unsigned c = 0; c < 2u; c++) {
        if (LIVE_MAX - at < 10u) {
            return -1;
        }
        file[at] = 'C';
        file[at + 1u] = (uint8_t)c;
        const int32_t n = jim_sounds_export(c ? JIM_UNIT_DRUM : JIM_UNIT_SYNTH, file + at + 6u, LIVE_MAX - at - 10u);
        if (n < 0) {
            return -1;
        }
        jim_put32(file + at + 2u, (uint32_t)n);
        at += 6u + (uint32_t)n;
    }
    for (unsigned i = 0; i < PLACE_COUNT; i++) {
        const jim_unit unit = (jim_unit)places[i].unit;
        const unsigned place = places[i].place;
        if (LIVE_MAX - at < 12u) {
            return -1;
        }
        file[at] = 'P';
        file[at + 1u] = (uint8_t)unit;
        file[at + 2u] = (uint8_t)place;
        const jim_module *m = jim_os_slot_module(unit, place);
        file[at + 3u] = (uint8_t)((place == JIM_NOTE_PLACE && jim_os_note_is_on(unit) ? P_ON : 0u) |
                                  (!m && (live.emptied & 1u << i) ? P_EMPTIED : 0u));
        int32_t n = 0;
        if (m) {
            jim_str_copy(one.name, (int)sizeof one.name, m->name && m->name[0] ? m->name : "module");
            one.channel = 0;
            one.count = 1;
            one.has_voice = 0;
            one.has_drum_env = 0;
            one.mod_count = 0;
            one.modules[0].place = 0;
            jim_sound_capture_place(unit, place, m, &one.modules[0]);
            n = jim_sound_encode(&one, file + at + 8u, LIVE_MAX - at - 12u);
            n = n < 0 ? 0 : n; /* can't be kept: kept empty */
        }
        jim_put32(file + at + 4u, (uint32_t)n);
        at += 8u + (uint32_t)n;
    }
    for (unsigned i = 0; i < NAMED_ONLY; i++) { /* which module fills the recorder's place and the input's */
        const jim_module *m = jim_os_slot_module((jim_unit)named_only[i], 0);
        const uint32_t idn = m ? length_of(m->id) : 0u;
        if (!idn || idn > 255u) {
            continue;
        }
        if (LIVE_MAX - at < 4u + idn) {
            return -1;
        }
        file[at++] = 'F';
        file[at++] = named_only[i];
        file[at++] = 0;
        file[at++] = (uint8_t)idn;
        for (uint32_t k = 0; k < idn; k++) {
            file[at++] = (uint8_t)m->id[k];
        }
    }
    { /* the master's chain */
        master_capture();
        if (LIVE_MAX - at < 9u) {
            return -1;
        }
        const int32_t n = jim_sound_encode(&one, file + at + 5u, LIVE_MAX - at - 9u);
        if (n > 0) {
            file[at] = 'M';
            jim_put32(file + at + 1u, (uint32_t)n);
            at += 5u + (uint32_t)n;
        }
    }
    for (unsigned c = 0; c < 2u; c++) { /* where each sound came from */
        const jim_unit unit = c ? JIM_UNIT_DRUM : JIM_UNIT_SYNTH;
        for (int s = 0; s < JIM_SOUNDS; s++) {
            const char *id = 0, *name = 0;
            int user = 0;
            if (jim_sounds_origin(unit, s, &id, &user, &name) != 0) {
                continue;
            }
            const uint32_t idn = length_of(id), nn = length_of(name);
            if (idn > 255u || nn > 255u || LIVE_MAX - at < 10u + idn + nn) {
                return -1;
            }
            file[at++] = 'O';
            file[at++] = (uint8_t)c;
            file[at++] = (uint8_t)s;
            file[at++] = (uint8_t)(user != 0);
            file[at++] = (uint8_t)idn;
            for (uint32_t i = 0; i < idn; i++) {
                file[at++] = (uint8_t)id[i];
            }
            file[at++] = (uint8_t)nn;
            for (uint32_t i = 0; i < nn; i++) {
                file[at++] = (uint8_t)name[i];
            }
        }
    }
    if (LIVE_MAX - at < 1u + 2u * JIM_OS_SCENES + 6u + other_bytes + 2u + 2u + 4u) {
        return -1;
    }
    uint16_t scenes[JIM_OS_SCENES];
    jim_os_scenes(scenes);
    file[at++] = 'S'; /* E358: the mute scenes */
    for (unsigned k = 0; k < JIM_OS_SCENES; k++) {
        file[at++] = (uint8_t)scenes[k];
        file[at++] = (uint8_t)(scenes[k] >> 8);
    }
    file[at++] = 'N'; /* E359: which master snapshot is in use, and the other's file */
    file[at++] = live.master_now;
    jim_put32(file + at, other_bytes);
    at += 4u;
    for (uint32_t i = 0; i < other_bytes; i++) {
        file[at++] = other_master[i];
    }
    file[at++] = 'R'; /* issue #66: the radio's de-emphasis */
    file[at++] = jim_service_radio.deemphasis;
    file[at++] = 'W'; /* the mode on screen */
    file[at++] = (uint8_t)jim_os_mode_now();
    jim_put32(file + at, jim_crc32(file, at));
    return (int32_t)(at + 4u);
}

JIM_COLD void jim_live_save(void)
{
    if (!live.restored) {
        return; /* what's on storage hasn't been read yet: never overwrite it with the defaults */
    }
    const uint32_t sig = signature();
    const uint8_t mode = (uint8_t)jim_os_mode_now();
    if (sig == live.saved_sig && mode == live.saved_mode) {
        return;
    }
    const int32_t n = make();
    live.held = 0; /* `file` is no longer the one read at start */
    live.saved = 1;
    if (n < 0 || jim_store_write(LIVE_DIR, LIVE_FILE, file, (uint32_t)n) != 0) {
        jim_hal_log(JIM_LOG_WARN, "live", "the setup couldn't be saved");
        live.saved_sig = sig; /* not again until it changes */
        return;
    }
    live.saved_sig = signature(); /* after: a sample written while saving counts as saved */
    live.saved_mode = mode;
    live.seen_sig = live.saved_sig;
    jim_hal_log(JIM_LOG_INFO, "live", "setup saved");
}

/* Finds the module a place record names: the one there now, else the catalogue's note effects and clocks. */
JIM_COLD static const jim_module *module_named(jim_unit unit, unsigned place, const char *id)
{
    const jim_module *now = jim_os_slot_module(unit, place);
    if (now && now->id && jim_str_equal(now->id, id)) {
        return now;
    }
    const jim_module *const *list;
    const uint32_t kinds[6] = { JIM_MODULE_NOTE, JIM_MODULE_CLOCK, JIM_MODULE_MASTER,
                                JIM_MODULE_SYNTH_EXPRESSION, JIM_MODULE_DRUM_EXPRESSION, JIM_MODULE_EFFECT };
    for (unsigned k = 0; k < 6u; k++) { /* E357: an effect, a send's */
        const unsigned n = jim_audio_catalogue_of(kinds[k], &list);
        for (unsigned i = 0; i < n; i++) {
            if (list[i]->id && jim_str_equal(list[i]->id, id)) {
                return list[i];
            }
        }
    }
    return 0;
}

/* The file, read into `file` and checked, once a start: its bytes; 0: there is none (asked again at the next call:
 * it may come), or it is damaged or another version's (said once, and not asked again); -2: the store isn't ready. */
JIM_COLD static int32_t held_file(void)
{
    if (live.held) {
        return (int32_t)live.bytes;
    }
    const int32_t n = jim_store_read(LIVE_DIR, LIVE_FILE, 0, file, LIVE_MAX);
    if (n <= 0) {
        return n == -2 ? -2 : 0;
    }
    const uint32_t bytes = (uint32_t)n;
    live.held = 1;
    live.bytes = 0;
    if (bytes < 9u || file[0] != 'J' || file[1] != 'L' || file[2] != 'I' || file[3] != 'V' ||
        jim_get32(file + bytes - 4u) != jim_crc32(file, bytes - 4u)) {
        jim_hal_log(JIM_LOG_WARN, "live", "the saved setup is damaged: starting fresh");
    } else if (file[4] != LIVE_VERSION) {
        jim_hal_log(JIM_LOG_WARN, "live", "the saved setup is from another JimOS: starting fresh");
    } else {
        live.bytes = bytes;
    }
    return (int32_t)live.bytes;
}

/* The record at `at`: its length, or 0 if it isn't one of this version's or runs past `end`. */
JIM_COLD static uint32_t record_bytes(uint32_t at, uint32_t end)
{
    const uint32_t left = end - at;
    uint32_t head = 0, n = 0;
    switch (file[at]) {
    case 'C':
    case 'N':
        head = 6u;
        n = left >= head ? jim_get32(file + at + 2u) : 0u;
        break;
    case 'P':
        head = 8u;
        n = left >= head ? jim_get32(file + at + 4u) : 0u;
        break;
    case 'M':
        head = 5u;
        n = left >= head ? jim_get32(file + at + 1u) : 0u;
        break;
    case 'F':
        head = 4u;
        n = left >= head ? file[at + 3u] : 0u;
        break;
    case 'O':
        head = 6u;
        n = left >= head ? file[at + 4u] : 0u;
        n += left >= head + n ? file[at + 5u + n] : 0u;
        break;
    case 'S':
        head = 1u + 2u * JIM_OS_SCENES;
        break;
    case 'T':
        head = 6u;
        break;
    case 'R':
    case 'W':
        head = 2u;
        break;
    default:
        return 0;
    }
    return left >= head && n <= left - head ? head + n : 0u;
}

/* The id of the module the held file names for a fixed place, or null: it names none (or there is no file). Until
 * the next call. */
JIM_COLD static const char *named(jim_unit unit, unsigned place)
{
    static char id[JIM_SOUND_ID_MAX] MAIN_LOOP_DATA;
    const int source = (unit == JIM_UNIT_SYNTH || unit == JIM_UNIT_DRUM) && place == 0u;
    const uint32_t end = live.held && live.bytes ? live.bytes - 4u : 0u;
    for (uint32_t at = 5u, n; at < end && (n = record_bytes(at, end)) != 0u; at += n) {
        const uint8_t *r = file + at;
        const uint8_t *sound = 0;
        uint32_t bytes = 0;
        if (r[0] == 'F' && r[1] == unit && r[2] == place && r[3] && r[3] < sizeof id) {
            for (uint32_t i = 0; i < r[3]; i++) {
                id[i] = (char)r[4u + i];
            }
            id[r[3]] = 0;
            return id;
        }
        if (r[0] == 'P' && r[1] == unit && r[2] == place) {
            sound = r + 8u;
            bytes = n - 8u;
        } else if (r[0] == 'C' && source && r[1] == (unit == JIM_UNIT_DRUM) && n > 6u && r[6] < JIM_SOUNDS) {
            uint32_t in = 7u; /* the channel's eight sounds, each u16 length and a sound file: the one in play */
            for (unsigned i = 0; i <= r[6] && n - in >= 2u; i++) {
                const uint32_t k = r[in] | (uint32_t)r[in + 1u] << 8;
                if (k > n - in - 2u) {
                    break;
                }
                if (i == r[6]) {
                    sound = r + in + 2u;
                    bytes = k;
                }
                in += 2u + k;
            }
        }
        if (sound && bytes && jim_sound_decode(&one, sound, bytes) == JIM_SOUND_OK && one.count && one.modules[0].id[0]) {
            jim_str_copy(id, (int)sizeof id, one.modules[0].id);
            return id;
        }
        if (sound || (r[0] == 'P' && r[1] == unit && r[2] == place)) {
            return 0; /* its record names none */
        }
    }
    return 0;
}

JIM_COLD const char *jim_live_names(jim_unit unit, unsigned place)
{
    if (live.restored || held_file() <= 0) {
        return 0;
    }
    return named(unit, place);
}

JIM_COLD int jim_live_emptied(jim_unit unit, unsigned place)
{
    if (live.restored) { /* as the owner left it since */
        for (unsigned i = 0; i < PLACE_COUNT; i++) {
            if (places[i].unit == unit && places[i].place == place) {
                return (live.emptied & 1u << i) && !jim_os_slot_module(unit, place);
            }
        }
        return 0;
    }
    if (held_file() <= 0) {
        return 0;
    }
    const uint32_t end = live.bytes - 4u; /* as the file says: its record of the place, empty and marked */
    for (uint32_t at = 5u, n; at < end && (n = record_bytes(at, end)) != 0u; at += n) {
        const uint8_t *r = file + at;
        if (r[0] == 'P' && r[1] == unit && r[2] == place) {
            return n == 8u && (r[3] & P_EMPTIED);
        }
    }
    return 0;
}

JIM_COLD void jim_live_set_emptied(jim_unit unit, unsigned place)
{
    for (unsigned i = 0; i < PLACE_COUNT; i++) {
        if (places[i].unit == unit && places[i].place == place) {
            live.emptied |= (uint16_t)(1u << i);
        }
    }
}

/* Whether a fixed place holds another module than the file names, the file naming none included: the setup is then
 * saved again, so what fills each place now is what the next start finds named. With no storage there is nowhere to
 * keep it. */
JIM_COLD static int names_differ(void)
{
    jim_storage_info info;
    if (live.saved || jim_hal_storage_info(&info) != 0) {
        return 0;
    }
    for (unsigned i = 0; i < FIXED_COUNT; i++) {
        const jim_module *m = jim_os_slot_module((jim_unit)fixed[i].unit, fixed[i].place);
        const char *id = named((jim_unit)fixed[i].unit, fixed[i].place);
        if (id ? !m || !m->id || !jim_str_equal(m->id, id) : m != 0) {
            return 1;
        }
    }
    return 0;
}

JIM_COLD static void restore(uint32_t bytes)
{
    const uint32_t end = bytes - 4u;
    uint32_t at = 5;
    while (at < end) {
        if (file[at] == 'T' && end - at >= 6u) { /* the transport, asked for as a module would (the reducer checks) */
            const uint32_t tempo = (uint32_t)(file[at + 1u] | file[at + 2u] << 8);
            if (tempo) {
                (void)jim_audio_request(JIM_ACTION_SET_TEMPO, (int32_t)tempo);
            }
            (void)jim_audio_request(JIM_ACTION_SET_METER, file[at + 3u]);
            if (file[at + 4u] < JIM_GROOVE_TYPES) {
                (void)jim_audio_request(JIM_ACTION_SET_GROOVE, JIM_GROOVE_ACTION(file[at + 4u], (int8_t)file[at + 5u]));
            }
            at += 6u;
        } else if (file[at] == 'N' && end - at >= 6u) { /* E359: the master snapshots */
            const uint32_t n = jim_get32(file + at + 2u);
            if (n > end - at - 6u || n > sizeof other_master) {
                break;
            }
            live.master_now = file[at + 1u] ? 1u : 0u;
            for (uint32_t i = 0; i < n; i++) {
                other_master[i] = file[at + 6u + i];
            }
            other_bytes = n;
            at += 6u + n;
        } else if (file[at] == 'S' && end - at >= 1u + 2u * JIM_OS_SCENES) { /* E358: the mute scenes */
            uint16_t scenes[JIM_OS_SCENES];
            for (unsigned k = 0; k < JIM_OS_SCENES; k++) {
                scenes[k] = (uint16_t)(file[at + 1u + 2u * k] | file[at + 2u + 2u * k] << 8);
            }
            jim_os_set_scenes(scenes);
            at += 1u + 2u * JIM_OS_SCENES;
        } else if (file[at] == 'F' && record_bytes(at, end)) { /* a fixed place's module: taken as it was filled */
            at += record_bytes(at, end);
        } else if (file[at] == 'R' && end - at >= 2u) { /* issue #66: asked for as a module would (the reducer checks) */
            (void)jim_audio_request(JIM_ACTION_HOST_RADIO_DEEMPHASIS, file[at + 1u]);
            at += 2u;
        } else if (file[at] == 'W' && end - at >= 2u) {
            live.saved_mode = file[at + 1u];
            jim_os_restore_mode(file[at + 1u]);
            at += 2u;
        } else if (file[at] == 'C' && end - at >= 6u) {
            const uint32_t n = jim_get32(file + at + 2u);
            if (n > end - at - 6u) {
                break;
            }
            (void)jim_sounds_import(file[at + 1u] ? JIM_UNIT_DRUM : JIM_UNIT_SYNTH, file + at + 6u, n);
            at += 6u + n;
        } else if (file[at] == 'P' && end - at >= 8u) {
            const jim_unit unit = (jim_unit)file[at + 1u];
            const unsigned place = file[at + 2u];
            const int on = file[at + 3u] & P_ON;
            const int emptied = file[at + 3u] & P_EMPTIED;
            const uint32_t n = jim_get32(file + at + 4u);
            if (n > end - at - 8u || (unsigned)unit >= JIM_UNITS) {
                break;
            }
            int kept = 0;
            for (unsigned i = 0; i < PLACE_COUNT; i++) {
                if (places[i].unit == unit && places[i].place == place) {
                    kept = 1;
                    if (!n && emptied) { /* the owner's "none": it stays empty from here on too */
                        live.emptied |= (uint16_t)(1u << i);
                    }
                }
            }
            if (!kept) { /* not a place the setup keeps: not this version's record */
                break;
            }
            if (!n) {
                if (jim_os_slot_module(unit, place) &&
                    (emptied || place == JIM_NOTE_PLACE || (unit == JIM_UNIT_MASTER && place == JIM_SEND_PLACE + 1u))) {
                    /* emptied: by the owner's "none"; a note effect; E357: a send (the first's place is the note
                     * effect's) */
                    jim_os_put(unit, place, 0);
                }
            } else if (jim_sound_decode(&one, file + at + 8u, n) == JIM_SOUND_OK) {
                const jim_sound_module *m = &one.modules[0];
                const jim_module *e = module_named(unit, place, m->id);
                if (e && e == jim_os_slot_module(unit, place) && jim_os_live_loadable(e)) {
                    jim_os_set_values(unit, place, m->values); /* too big to put again (the tape): loaded live */
                    if (m->state_bytes && jim_os_load_live(unit, place, m->state, m->state_bytes, m->state_version)) {
                        jim_hal_log(JIM_LOG_WARN, "live", "a module's settings couldn't be loaded");
                    }
                } else if (!e) {
                    /* its place left empty. Said only of a module that isn't installed: one that is, but not of
                     * this place's type (its file replaced by another kind's since), is nothing missing */
                    if (!jim_audio_find(m->id)) {
                        jim_modules_missing("a module of the saved setup", m->id);
                    }
                } else if (jim_os_put_loaded(unit, place, e, m->values, m->state, m->state_bytes, m->state_version) ==
                               0 &&
                           place == JIM_NOTE_PLACE) {
                    jim_os_note_on(unit, on);
                }
            }
            at += 8u + n;
        } else if (file[at] == 'M' && end - at >= 5u) {
            const uint32_t n = jim_get32(file + at + 1u);
            if (n > end - at - 5u) {
                break;
            }
            if (jim_sound_decode(&one, file + at + 5u, n) == JIM_SOUND_OK) {
                jim_sound_apply_chain(JIM_UNIT_MASTER, &one, 1u);
            }
            at += 5u + n;
        } else if (file[at] == 'O' && end - at >= 6u) {
            const uint32_t idn = file[at + 4u];
            if (end - at < 6u + idn || end - at < 6u + idn + file[at + 5u + idn]) {
                break;
            }
            const uint32_t nn = file[at + 5u + idn];
            char id[JIM_SOUND_ID_MAX], name[JIM_NAME_MAX + 1u];
            uint32_t i = 0;
            for (; i < idn && i + 1u < sizeof id; i++) {
                id[i] = (char)file[at + 5u + i];
            }
            id[i] = 0;
            for (i = 0; i < nn && i + 1u < sizeof name; i++) {
                name[i] = (char)file[at + 6u + idn + i];
            }
            name[i] = 0;
            jim_sounds_set_origin(file[at + 1u] ? JIM_UNIT_DRUM : JIM_UNIT_SYNTH, file[at + 2u], id, file[at + 3u], name);
            at += 6u + idn + nn;
        } else {
            break;
        }
    }
    jim_hal_log(JIM_LOG_INFO, "live", "setup restored");
}

JIM_COLD int jim_live_master_flip(void)
{
    master_capture();
    const int32_t n = jim_sound_encode(&one, master_file, sizeof master_file);
    if (n <= 0) {
        return -1; /* (the caller logs: this file's strings are in L1) */
    }
    if (other_bytes && jim_sound_decode(&one, other_master, other_bytes) == JIM_SOUND_OK) {
        jim_sound_apply_chain(JIM_UNIT_MASTER, &one, 1u);
    } /* none yet: the other starts as a copy of this one */
    for (int32_t i = 0; i < n; i++) {
        other_master[i] = master_file[i];
    }
    other_bytes = (uint32_t)n;
    live.master_now ^= 1u;
    return live.master_now;
}

JIM_COLD int jim_live_restored(void)
{
    return live.restored;
}

/* The setup as it stands differs from the file with nothing changed since (a fixed place filled by another module
 * than the file names): saved once it has stayed so, as any change. */
JIM_COLD static void unsettle(uint32_t now_ms)
{
    live.saved_sig = ~live.seen_sig;
    live.seen_at = now_ms;
}

JIM_COLD void jim_live_tick(uint32_t now_ms, int keys_held)
{
    if ((int32_t)(now_ms - live.next_check) < 0) {
        return;
    }
    live.next_check = now_ms + (live.restored ? CHECK_MS : 200u);
    if (!live.restored) {
        const int32_t n = held_file();
        if (n == -2) {
            return; /* the store isn't ready yet: again soon */
        }
        if (n > 0) {
            restore((uint32_t)n);
        }
        live.saved_sig = live.seen_sig = signature(); /* before `restored`: the restore itself isn't logged a change */
        live.restored = 1;
        live.baseline = n > 0;
        if (!live.baseline && names_differ()) { /* no setup yet: the first of each kind, kept from now on */
            unsettle(now_ms);
        }
        live.next_check = now_ms + 500u; /* the tape's and mixer's settings reach them through the audio path */
        return;
    }
    if (live.baseline && jim_audio_settling()) { /* E147: a restored sample still loading: the setup isn't whole yet */
        live.next_check = now_ms + 500u; /* and once it is: its settings reach it through the audio path */
        return;
    }
    const uint32_t sig = signature();
    if (live.baseline) { /* what was restored, as it now reads: nothing to save, unless a fixed place holds another
                          * module than it named */
        live.baseline = 0;
        live.saved_sig = live.seen_sig = sig;
        if (names_differ()) {
            unsettle(now_ms);
        }
        return;
    }
    if (sig == live.saved_sig) {
        return;
    }
    if (sig != live.seen_sig) { /* still changing: wait until it settles */
        live.seen_sig = sig;
        live.seen_at = now_ms;
        return;
    }
    if (!keys_held && now_ms - live.seen_at >= SETTLE_MS) {
        jim_live_save();
    }
}
