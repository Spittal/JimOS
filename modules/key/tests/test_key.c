/*
 * The key (modules/key): every note of 0-127 in every root, scale and snap against a reference written here from the
 * scales' notes, what a note-off ends (the note its note-on gave, whatever changed since), two notes giving one, the
 * queue past JIM_NOTES_MAX a chunk, a stop, and the same events at any chunk size. The golden hash covers every
 * root, scale, snap and note; if you change what it plays on purpose, look at the notes first, then update
 * GOLDEN_SNAPS and say why in the commit message.
 */
#include "jim/engines/key.h"
#include "support/test.h"

#define GOLDEN_SNAPS 0x03ef2ccfu
#define CHOICE(i, n) ((q15)((i) * Q15_MAX / ((n) - 1))) /* what the host sends for the i-th of n choices */

static uint64_t memory[128];

static void *fresh(void)
{
    CHECK(jim_engine_key.state_size <= sizeof memory);
    for (uint32_t i = 0; i < sizeof memory / sizeof memory[0]; i++) {
        memory[i] = 0;
    }
    const jim_module_config config = { .max_frames = 64u };
    jim_engine_key.init(memory, &config);
    return memory;
}

static void event(void *s, uint8_t type, uint8_t note, uint8_t velocity, uint8_t param, q15 value)
{
    const jim_event e = { 0, type, note, velocity, param, value };
    jim_engine_key.handle_event(s, &e);
}

static void set(void *s, uint8_t param, uint32_t i, uint32_t n)
{
    event(s, JIM_EVENT_PARAM, 0, 0, param, CHOICE(i, n));
}

static jim_event out[JIM_NOTES_MAX];

static uint32_t take(void *s)
{
    return jim_engine_key.notes(s, 64, out, JIM_NOTES_MAX);
}

/* The note a key gives, alone. */
static int snapped(void *s, uint8_t note)
{
    event(s, JIM_EVENT_NOTE_ON, note, 100, 0, 0);
    CHECK_EQ_I(take(s), 1);
    const int got = out[0].note;
    event(s, JIM_EVENT_NOTE_OFF, note, 0, 0, 0);
    CHECK_EQ_I(take(s), 1);
    CHECK_EQ_I(out[0].note, got);
    return got;
}

/* The reference: each scale as its notes, written out, in the module's order. */
static const uint8_t scale_notes[JIM_INKEY_SCALES][13] = {
    { 0, 2, 4, 5, 7, 9, 11, 0xFF },  /* major */
    { 0, 2, 3, 5, 7, 8, 10, 0xFF },  /* minor */
    { 0, 2, 3, 5, 7, 9, 10, 0xFF },  /* dorian */
    { 0, 2, 4, 5, 7, 9, 10, 0xFF },  /* mixolydian */
    { 0, 2, 4, 6, 7, 9, 11, 0xFF },  /* lydian */
    { 0, 1, 3, 5, 7, 8, 10, 0xFF },  /* phrygian */
    { 0, 1, 3, 5, 6, 8, 10, 0xFF },  /* locrian */
    { 0, 2, 3, 5, 7, 8, 11, 0xFF },  /* harmonic minor */
    { 0, 2, 3, 5, 7, 9, 11, 0xFF },  /* melodic minor */
    { 0, 2, 4, 7, 9, 0xFF },         /* major pentatonic */
    { 0, 3, 5, 7, 10, 0xFF },        /* minor pentatonic */
    { 0, 3, 5, 6, 7, 10, 0xFF },     /* blues */
    { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 0xFF }, /* chromatic */
};

static int reference_in(int root, int scale, int note)
{
    for (int i = 0; scale_notes[scale][i] != 0xFF; i++) {
        if ((note - root - scale_notes[scale][i]) % 12 == 0) {
            return 1;
        }
    }
    return 0;
}

/* Nearest (a tie: the lower), down (the highest at or below; none: the lowest above), up (the other way round). */
static int reference(int root, int scale, int snap, int note)
{
    int below = -1, above = -1;
    for (int n = note; n >= 0 && below < 0; n--) {
        below = reference_in(root, scale, n) ? n : -1;
    }
    for (int n = note; n <= 127 && above < 0; n++) {
        above = reference_in(root, scale, n) ? n : -1;
    }
    if (below < 0 || above < 0) {
        return below < 0 ? above : below;
    }
    if (snap == 1) {
        return below;
    }
    if (snap == 2) {
        return above;
    }
    return note - below <= above - note ? below : above;
}

/* Every root, scale, snap and note, as the reference; hashed. */
static void test_every_note(void)
{
    void *s = fresh();
    uint32_t hash = TEST_HASH_START;
    int moved = 0;
    for (uint32_t root = 0; root < 12u; root++) {
        set(s, JIM_INKEY_PARAM_ROOT, root, 12u);
        for (uint32_t scale = 0; scale < JIM_INKEY_SCALES; scale++) {
            set(s, JIM_INKEY_PARAM_SCALE, scale, JIM_INKEY_SCALES);
            for (uint32_t snap = 0; snap < 3u; snap++) {
                set(s, JIM_INKEY_PARAM_SNAP, snap, 3u);
                for (int note = 0; note < 128; note++) {
                    const int got = snapped(s, (uint8_t)note);
                    const int want = reference((int)root, (int)scale, (int)snap, note);
                    if (got != want) {
                        CHECK_EQ_I(got, want);
                        return;
                    }
                    moved += got != note;
                    const int32_t a = (int32_t)(root << 16 | scale << 8 | snap), b = got;
                    hash = test_hash_stereo(hash, &a, &b, 1);
                }
            }
        }
    }
    CHECK(moved > 0);
    CHECK_EQ_I(hash, GOLDEN_SNAPS);
}

/* A few by name: c major, nearest: c# to c (halfway: down), f# to f; down and up; d major's lowest c goes up. */
static void test_by_name(void)
{
    void *s = fresh();
    CHECK_EQ_I(snapped(s, 61), 60);
    CHECK_EQ_I(snapped(s, 66), 65);
    CHECK_EQ_I(snapped(s, 64), 64);
    set(s, JIM_INKEY_PARAM_SNAP, 2, 3); /* up */
    CHECK_EQ_I(snapped(s, 61), 62);
    set(s, JIM_INKEY_PARAM_SCALE, 10, JIM_INKEY_SCALES); /* minor pentatonic: c d# f g a# */
    CHECK_EQ_I(snapped(s, 61), 63);
    set(s, JIM_INKEY_PARAM_SNAP, 1, 3); /* down */
    CHECK_EQ_I(snapped(s, 62), 60);
    set(s, JIM_INKEY_PARAM_SCALE, 0, JIM_INKEY_SCALES);
    set(s, JIM_INKEY_PARAM_ROOT, 2, 12); /* d major: c# d e f# g a b */
    CHECK_EQ_I(snapped(s, 0), 1);       /* nothing below: up */
    CHECK_EQ_I(snapped(s, 60), 59);
    set(s, JIM_INKEY_PARAM_SCALE, 12, JIM_INKEY_SCALES); /* chromatic: as played */
    for (int n = 0; n < 128; n++) {
        CHECK_EQ_I(snapped(s, (uint8_t)n), n);
    }
}

/* A note-off ends the note its note-on gave, though the key changed since; it keeps the velocity, the id and shift. */
static void test_release(void)
{
    void *s = fresh();
    event(s, JIM_EVENT_NOTE_ON, 61, 77, JIM_NOTE_SHIFT, 4);
    CHECK_EQ_I(take(s), 1);
    CHECK_EQ_I(out[0].note, 60);
    CHECK_EQ_I(out[0].velocity, 77);
    CHECK_EQ_I(out[0].param, JIM_NOTE_SHIFT);
    CHECK_EQ_I(JIM_NOTE_ID(&out[0]), 4);
    set(s, JIM_INKEY_PARAM_SNAP, 2, 3); /* up: 61 would give 62 now */
    event(s, JIM_EVENT_NOTE_OFF, 61, 20, 0, 4);
    CHECK_EQ_I(take(s), 1);
    CHECK_EQ_I(out[0].type, JIM_EVENT_NOTE_OFF);
    CHECK_EQ_I(out[0].note, 60);
    CHECK_EQ_I(out[0].velocity, 20);
    CHECK_EQ_I(JIM_NOTE_ID(&out[0]), 4);
    event(s, JIM_EVENT_NOTE_OFF, 61, 0, 0, 0); /* nothing held: as it came */
    CHECK_EQ_I(take(s), 1);
    CHECK_EQ_I(out[0].note, 61);
}

/* Two notes giving one: struck again, ended by the last released. The same note again: the first ends. */
static void test_overlap(void)
{
    void *s = fresh();
    event(s, JIM_EVENT_NOTE_ON, 60, 100, 0, 0);
    event(s, JIM_EVENT_NOTE_ON, 61, 90, 0, 0);
    CHECK_EQ_I(take(s), 2);
    CHECK_EQ_I(out[1].note, 60);
    CHECK_EQ_I(out[1].velocity, 90);
    event(s, JIM_EVENT_NOTE_OFF, 60, 0, 0, 0);
    CHECK_EQ_I(take(s), 0); /* 61 still holds it */
    event(s, JIM_EVENT_NOTE_OFF, 61, 0, 0, 0);
    CHECK_EQ_I(take(s), 1);
    CHECK_EQ_I(out[0].note, 60);
    event(s, JIM_EVENT_NOTE_ON, 63, 100, 0, 0);
    event(s, JIM_EVENT_NOTE_ON, 63, 100, 0, 0);
    CHECK_EQ_I(take(s), 3); /* 62 on, off, on */
    CHECK_EQ_I(out[1].type, JIM_EVENT_NOTE_OFF);
    event(s, JIM_EVENT_NOTE_OFF, 63, 0, 0, 0);
    CHECK_EQ_I(take(s), 1);
    event(s, JIM_EVENT_NOTE_ON, 64, 100, 0, 1); /* the same note, other ids: two notes */
    event(s, JIM_EVENT_NOTE_ON, 64, 100, 0, 2);
    event(s, JIM_EVENT_NOTE_OFF, 64, 0, 0, 1);
    CHECK_EQ_I(take(s), 3);
    CHECK_EQ_I(out[2].type, JIM_EVENT_NOTE_OFF);
    CHECK_EQ_I(JIM_NOTE_ID(&out[2]), 1);
}

/* More than a chunk takes waits, in order; more held than it keeps: the oldest ends; a stop forgets everything. */
static void test_queue_and_stop(void)
{
    void *s = fresh();
    set(s, JIM_INKEY_PARAM_SCALE, 12, JIM_INKEY_SCALES); /* chromatic: every note its own */
    for (uint8_t n = 0; n < 20; n++) {
        event(s, JIM_EVENT_NOTE_ON, (uint8_t)(40 + n), 100, 0, 0);
    }
    CHECK_EQ_I(take(s), JIM_NOTES_MAX);
    CHECK_EQ_I(out[15].note, 55);
    CHECK_EQ_I(take(s), 4);
    CHECK_EQ_I(out[3].note, 59);
    for (uint8_t n = 20; n < JIM_INKEY_HELD; n++) {
        event(s, JIM_EVENT_NOTE_ON, (uint8_t)(40 + n), 100, 0, 0);
    }
    take(s);
    event(s, JIM_EVENT_NOTE_ON, 100, 100, 0, 0);
    CHECK_EQ_I(take(s), 2);
    CHECK_EQ_I(out[0].type, JIM_EVENT_NOTE_OFF);
    CHECK_EQ_I(out[0].note, 40);
    event(s, JIM_EVENT_NOTE_ON, 30, 100, 0, 0);
    event(s, JIM_EVENT_STOP, 0, 0, 0, 0);
    CHECK_EQ_I(take(s), 1);
    CHECK_EQ_I(out[0].type, JIM_EVENT_STOP);
    event(s, JIM_EVENT_NOTE_OFF, 100, 0, 0, 0);
    CHECK_EQ_I(take(s), 1);
}

/* The same events whatever the chunk and however few a chunk takes, nothing left sounding. */
typedef struct step {
    uint32_t frame;
    jim_event e;
} step;
#define AT(f, t, n, v, p, x) { (f) * 448u, { 0, (t), (n), (v), (p), (x) } }
static const step script[] = {
    AT(1, JIM_EVENT_NOTE_ON, 61, 100, 0, 0),  AT(1, JIM_EVENT_NOTE_ON, 66, 90, 0, 0),
    AT(2, JIM_EVENT_PARAM, 0, 0, JIM_INKEY_PARAM_SCALE, CHOICE(7, JIM_INKEY_SCALES)),
    AT(2, JIM_EVENT_PARAM, 0, 0, JIM_INKEY_PARAM_ROOT, CHOICE(9, 12)),
    AT(3, JIM_EVENT_NOTE_ON, 61, 80, 0, 0),   AT(3, JIM_EVENT_NOTE_ON, 70, 80, 0, 0),
    AT(4, JIM_EVENT_NOTE_OFF, 66, 0, 0, 0),   AT(4, JIM_EVENT_PARAM, 0, 0, JIM_INKEY_PARAM_SNAP, CHOICE(2, 3)),
    AT(5, JIM_EVENT_NOTE_ON, 71, 60, 0, 0),   AT(5, JIM_EVENT_NOTE_ON, 72, 60, 0, 0),
    AT(6, JIM_EVENT_NOTE_OFF, 61, 0, 0, 0),   AT(6, JIM_EVENT_NOTE_OFF, 70, 0, 0, 0),
    AT(7, JIM_EVENT_NOTE_OFF, 71, 0, 0, 0),   AT(8, JIM_EVENT_NOTE_ON, 40, 60, 0, 0),
    AT(9, JIM_EVENT_STOP, 0, 0, 0, 0),        AT(10, JIM_EVENT_NOTE_OFF, 72, 0, 0, 0),
    AT(10, JIM_EVENT_NOTE_OFF, 40, 0, 0, 0),
};
#define SCRIPT_FRAMES (12u * 448u)

static uint32_t run_script(uint32_t chunk, uint32_t max, int with_frames, int *hanging)
{
    void *s = fresh();
    uint8_t sounding[128] = { 0 };
    uint32_t hash = TEST_HASH_START, next = 0;
    for (uint32_t done = 0; done < SCRIPT_FRAMES; done += chunk) {
        while (next < sizeof script / sizeof script[0] && script[next].frame <= done) {
            jim_engine_key.handle_event(s, &script[next++].e);
        }
        jim_event got[JIM_NOTES_MAX];
        const uint32_t k = jim_engine_key.notes(s, chunk, got, max);
        CHECK(k <= max);
        for (uint32_t i = 0; i < k; i++) {
            const jim_event *e = &got[i];
            if (e->type == JIM_EVENT_STOP) {
                for (int n = 0; n < 128; n++) {
                    sounding[n] = 0;
                }
            } else {
                sounding[e->note] = e->type == JIM_EVENT_NOTE_ON;
            }
            const int32_t a = (int32_t)(with_frames ? done : 0u);
            const int32_t b = (int32_t)(e->type | (uint32_t)e->note << 8 | (uint32_t)e->velocity << 16);
            hash = test_hash_stereo(hash, &a, &b, 1);
        }
    }
    *hanging = 0;
    for (int n = 0; n < 128; n++) {
        *hanging += sounding[n];
    }
    return hash;
}

static void test_chunks(void)
{
    int hanging;
    const uint32_t h = run_script(64, JIM_NOTES_MAX, 1, &hanging);
    CHECK_EQ_I(hanging, 0);
    static const uint32_t chunks[] = { 7, 1, 14, 32 }; /* in the Blackfin simulator one odd size, the first */
    for (unsigned i = 0; i < (TEST_ON_HOST ? 4u : 1u); i++) {
        CHECK_EQ_I(run_script(chunks[i], JIM_NOTES_MAX, 1, &hanging), h);
    }
    if (!TEST_ON_HOST) {
        return; /* the rest (its own clock, other tempos, the other sizes): the host's */
    }
    const uint32_t order = run_script(64, JIM_NOTES_MAX, 0, &hanging);
    CHECK_EQ_I(run_script(64, 1, 0, &hanging), order);
    CHECK_EQ_I(hanging, 0);
}

int main(void)
{
    RUN(test_every_note);
    RUN_HOST(test_by_name);
    RUN_HOST(test_release);
    RUN_HOST(test_overlap);
    RUN_HOST(test_queue_and_stop);
    RUN(test_chunks);
    return test_summary();
}
