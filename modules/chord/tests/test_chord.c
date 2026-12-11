/*
 * The chord (modules/chord): the notes each note played gives, their velocities, the two pages of controls, what a
 * note-off ends (exactly what its note-on started, whatever changed since), overlapping chords sharing a note, the
 * queue past JIM_NOTES_MAX a chunk, a stop, save and load, and the same events at any chunk size. The golden hash
 * covers the script below; if you change what it plays on purpose, print the events, look at them, then update
 * GOLDEN_SCRIPT and say why in the commit message.
 */
#include "jim/engines/chord.h"
#include "support/test.h"

#define GOLDEN_SCRIPT 0x1fb0b642u

static uint64_t memory[256];

static void *fresh(void)
{
    CHECK(jim_engine_chord.state_size <= sizeof memory);
    for (uint32_t i = 0; i < sizeof memory / sizeof memory[0]; i++) {
        memory[i] = 0;
    }
    const jim_module_config config = { .max_frames = 64u };
    jim_engine_chord.init(memory, &config);
    return memory;
}

static void event(void *s, uint8_t type, uint8_t note, uint8_t velocity, uint8_t param, q15 value)
{
    const jim_event e = { 0, type, note, velocity, param, value };
    jim_engine_chord.handle_event(s, &e);
}

static void turn(void *s, uint8_t param, int detents)
{
    event(s, JIM_EVENT_TURN, 0, 0, param, (q15)detents);
}

static void tap(void *s, uint8_t which)
{
    event(s, JIM_EVENT_TAP, 0, 0, which, 0);
}

static jim_event out[64];

/* Every event waiting, `max` a call: how many. */
static uint32_t drain(void *s, uint32_t max)
{
    uint32_t n = 0, k;
    do {
        k = jim_engine_chord.notes(s, 64, out + n, max);
        CHECK(k <= max);
        n += k;
    } while (k && n + max <= 64u);
    return n;
}

static uint32_t press(void *s, uint8_t note, uint8_t velocity)
{
    event(s, JIM_EVENT_NOTE_ON, note, velocity, 0, 0);
    return drain(s, JIM_NOTES_MAX);
}

static uint32_t lift(void *s, uint8_t note)
{
    event(s, JIM_EVENT_NOTE_OFF, note, 0, 0, 0);
    return drain(s, JIM_NOTES_MAX);
}

/* Whether `note` is among out[0..n) as `type`. */
static int has(uint32_t n, uint8_t type, uint8_t note)
{
    for (uint32_t i = 0; i < n; i++) {
        if (out[i].type == type && out[i].note == note) {
            return 1;
        }
    }
    return 0;
}

/* It starts as a major triad at full velocity: the note played first, then those added. */
static void test_triad(void)
{
    void *s = fresh();
    CHECK_EQ_I(press(s, 60, 90), 3);
    CHECK_EQ_I(out[0].note, 60);
    CHECK_EQ_I(out[1].note, 64);
    CHECK_EQ_I(out[2].note, 67);
    for (int i = 0; i < 3; i++) {
        CHECK_EQ_I(out[i].type, JIM_EVENT_NOTE_ON);
        CHECK_EQ_I(out[i].velocity, 90);
        CHECK_EQ_I(out[i].frame, 0);
    }
    CHECK_EQ_I(drain(s, JIM_NOTES_MAX), 0); /* given once */
    CHECK_EQ_I(lift(s, 60), 3);
    CHECK(has(3, JIM_EVENT_NOTE_OFF, 60) && has(3, JIM_EVENT_NOTE_OFF, 64) && has(3, JIM_EVENT_NOTE_OFF, 67));
}

/* Six notes, each its own interval and velocity; 0 leaves a note out; the second page turns notes 5 and 6. */
static void test_six(void)
{
    void *s = fresh();
    turn(s, JIM_CHORD_PARAM_INTERVAL_C, 10);  /* note 3: +10 */
    turn(s, JIM_CHORD_PARAM_INTERVAL_D, -12); /* note 4: -12 */
    turn(s, JIM_CHORD_PARAM_VELOCITY_B, -50); /* note 2: 50 % */
    turn(s, JIM_CHORD_PARAM_VELOCITY_D, -75); /* note 4: 25 % */
    tap(s, 3);                                /* an orange click: notes 5-6 */
    turn(s, JIM_CHORD_PARAM_INTERVAL_A, 14);  /* note 5: +14 */
    turn(s, JIM_CHORD_PARAM_INTERVAL_B, -5);  /* note 6: -5 */
    turn(s, JIM_CHORD_PARAM_VELOCITY_A, -200); /* note 5: the least, 1 % */
    turn(s, JIM_CHORD_PARAM_INTERVAL_C, 3);   /* unused on this page */
    tap(s, 3);                                /* no third page */
    CHECK_EQ_I(press(s, 60, 100), 7);
    static const uint8_t notes[7] = { 60, 64, 67, 70, 48, 74, 55 };
    static const uint8_t velocities[7] = { 100, 100, 50, 100, 25, 1, 100 };
    for (int i = 0; i < 7; i++) {
        CHECK_EQ_I(out[i].note, notes[i]);
        CHECK_EQ_I(out[i].velocity, velocities[i]);
    }
    tap(s, 0); /* a blue click: back to notes 1-4 */
    turn(s, JIM_CHORD_PARAM_INTERVAL_A, -4); /* note 1 off */
    tap(s, 0); /* nothing before the first page */
    turn(s, JIM_CHORD_PARAM_INTERVAL_B, -7); /* note 2 off */
    CHECK_EQ_I(lift(s, 60), 7); /* what it started, not what it would start now */
    for (int i = 0; i < 7; i++) {
        CHECK(has(7, JIM_EVENT_NOTE_OFF, notes[i]));
    }
    CHECK_EQ_I(press(s, 60, 100), 5); /* 60, 70, 48, 74, 55 */
    CHECK(!has(5, JIM_EVENT_NOTE_ON, 64) && !has(5, JIM_EVENT_NOTE_ON, 67));
    CHECK_EQ_I(out[2].velocity, 25);
    CHECK_EQ_I(lift(s, 60), 5);
    CHECK_EQ_I(press(s, 61, 3), 5); /* a velocity's share, rounded, never 0 */
    CHECK_EQ_I(out[2].velocity, 1); /* 0.75 rounds to 1 */
    CHECK_EQ_I(out[3].velocity, 1); /* 0.03 is still a note */
}

/* The ranges: an interval stops at +-36, a velocity at 1 and 100 %; notes outside 0-127 are left out, and two added
 * at one interval sound once. */
static void test_edges(void)
{
    void *s = fresh();
    turn(s, JIM_CHORD_PARAM_INTERVAL_A, 100); /* +36 */
    turn(s, JIM_CHORD_PARAM_INTERVAL_B, -100); /* -36 */
    turn(s, JIM_CHORD_PARAM_VELOCITY_A, 50);   /* still 100 % */
    char text[16];
    CHECK_EQ_I(jim_engine_chord.show(s, JIM_CHORD_PARAM_INTERVAL_A, text, sizeof text), 1000);
    CHECK(text[0] == '+' && text[1] == '3' && text[2] == '6' && !text[3]);
    CHECK_EQ_I(jim_engine_chord.show(s, JIM_CHORD_PARAM_INTERVAL_B, text, sizeof text), 0);
    CHECK(text[0] == '-' && text[1] == '3' && text[2] == '6' && !text[3]);
    CHECK_EQ_I(jim_engine_chord.show(s, JIM_CHORD_PARAM_VELOCITY_A, text, sizeof text), 1000);
    CHECK(text[0] == '1' && text[1] == '0' && text[2] == '0' && text[3] == '%' && !text[4]);
    CHECK_EQ_I(jim_engine_chord.show(s, JIM_CHORD_PARAM_INTERVAL_C, text, sizeof text), 500);
    CHECK(text[0] == 'o' && text[1] == 'f' && text[2] == 'f' && !text[3]);
    CHECK_EQ_I(press(s, 100, 100), 2); /* 100, 64; 136 left out */
    CHECK_EQ_I(out[1].note, 64);
    CHECK_EQ_I(lift(s, 100), 2);
    CHECK_EQ_I(press(s, 20, 100), 2); /* 20, 56; -16 left out */
    CHECK_EQ_I(lift(s, 20), 2);
    s = fresh();
    turn(s, JIM_CHORD_PARAM_INTERVAL_A, 3); /* +7, as note 2 */
    CHECK_EQ_I(press(s, 60, 100), 2);       /* 60, 67 once */
    CHECK_EQ_I(lift(s, 60), 2);
    /* the second page: white and orange name nothing, and show nothing */
    tap(s, 3);
    CHECK_EQ_I(jim_engine_chord.show(s, JIM_CHORD_PARAM_INTERVAL_C, text, sizeof text), -2);
    const jim_controls *k = jim_engine_chord.controls(s);
    CHECK(k->params[0].name && k->params[0].name[9] == '5');
    CHECK(!k->params[2].name && !k->params[3].name);
    CHECK(k->taps[0] && !k->taps[3]);
    event(s, JIM_EVENT_SHOWN, 0, 0, 0, 0); /* opened or left: the first page again */
    CHECK(jim_engine_chord.controls(s)->params[0].name[9] == '1');
}

/* Two chords sharing a note: it is struck again, and ends with the last chord holding it. */
static void test_overlap(void)
{
    void *s = fresh();
    CHECK_EQ_I(press(s, 60, 100), 3); /* c e g */
    CHECK_EQ_I(press(s, 67, 100), 3); /* g b d: g again */
    CHECK(has(3, JIM_EVENT_NOTE_ON, 67));
    CHECK_EQ_I(lift(s, 60), 2); /* c, e: g still held by the second */
    CHECK(!has(2, JIM_EVENT_NOTE_OFF, 67));
    CHECK_EQ_I(lift(s, 67), 3);
    CHECK(has(3, JIM_EVENT_NOTE_OFF, 67) && has(3, JIM_EVENT_NOTE_OFF, 71) && has(3, JIM_EVENT_NOTE_OFF, 74));
    /* the same note again before its note-off: the first ends (all of it), the second starts */
    CHECK_EQ_I(press(s, 60, 100), 3);
    turn(s, JIM_CHORD_PARAM_INTERVAL_A, 1); /* +5 now */
    CHECK_EQ_I(press(s, 60, 80), 6);
    CHECK_EQ_I(out[0].type, JIM_EVENT_NOTE_OFF); /* 60, 64, 67 off */
    CHECK_EQ_I(out[2].type, JIM_EVENT_NOTE_OFF);
    CHECK_EQ_I(out[3].type, JIM_EVENT_NOTE_ON); /* 60, 65, 67 on */
    CHECK_EQ_I(lift(s, 60), 3);
    CHECK(has(3, JIM_EVENT_NOTE_OFF, 65));
    CHECK_EQ_I(lift(s, 60), 1); /* nothing held: passed as it came */
    CHECK_EQ_I(lift(s, 50), 1);
}

/* A note's id goes with every note it gives, and two notes of one number with different ids are two notes. */
static void test_ids(void)
{
    void *s = fresh();
    event(s, JIM_EVENT_NOTE_ON, 60, 100, JIM_NOTE_SHIFT, 5);
    CHECK_EQ_I(drain(s, JIM_NOTES_MAX), 3);
    for (int i = 0; i < 3; i++) {
        CHECK_EQ_I(JIM_NOTE_ID(&out[i]), 5);
        CHECK_EQ_I(out[i].param, JIM_NOTE_SHIFT);
    }
    event(s, JIM_EVENT_NOTE_ON, 60, 100, 0, 6);
    CHECK_EQ_I(drain(s, JIM_NOTES_MAX), 3);
    event(s, JIM_EVENT_NOTE_OFF, 60, 0, 0, 5);
    CHECK_EQ_I(drain(s, JIM_NOTES_MAX), 3);
    CHECK_EQ_I(JIM_NOTE_ID(&out[0]), 5);
    event(s, JIM_EVENT_NOTE_OFF, 60, 0, 0, 6);
    CHECK_EQ_I(drain(s, JIM_NOTES_MAX), 3);
    CHECK_EQ_I(JIM_NOTE_ID(&out[2]), 6);
}

/* More than a chunk takes waits for the next, in order; more notes held than it keeps: the oldest ends. A stop
 * forgets everything and stops the instrument. */
static void test_queue_and_stop(void)
{
    void *s = fresh();
    tap(s, 3);
    turn(s, JIM_CHORD_PARAM_INTERVAL_A, 1);
    turn(s, JIM_CHORD_PARAM_INTERVAL_B, 2);
    tap(s, 0);
    turn(s, JIM_CHORD_PARAM_INTERVAL_C, 3);
    turn(s, JIM_CHORD_PARAM_INTERVAL_D, 5);
    for (uint8_t n = 0; n < 3; n++) {
        event(s, JIM_EVENT_NOTE_ON, (uint8_t)(30 + 12 * n), 100, 0, 0); /* 7 notes each, none shared */
    }
    CHECK_EQ_I(jim_engine_chord.notes(s, 64, out, JIM_NOTES_MAX), JIM_NOTES_MAX);
    CHECK_EQ_I(out[0].note, 30);
    CHECK_EQ_I(out[7].note, 42);
    CHECK_EQ_I(out[14].note, 54);
    CHECK_EQ_I(jim_engine_chord.notes(s, 64, out, JIM_NOTES_MAX), 5);
    CHECK_EQ_I(out[0].note, 54 + 7); /* 54 and 58 went in the first */
    for (uint8_t n = 0; n + 3u < JIM_CHORD_HELD; n++) {
        event(s, JIM_EVENT_NOTE_ON, (uint8_t)(90 + n % 8u), 100, 0, (q15)(n + 1)); /* ids 1..29: all different */
        drain(s, JIM_NOTES_MAX);
    }
    event(s, JIM_EVENT_NOTE_ON, 10, 100, 0, 0); /* one more than it keeps: the oldest (30's) ends */
    CHECK_EQ_I(drain(s, JIM_NOTES_MAX), 14);
    CHECK_EQ_I(out[0].type, JIM_EVENT_NOTE_OFF);
    CHECK_EQ_I(out[0].note, 30);
    CHECK_EQ_I(out[7].type, JIM_EVENT_NOTE_ON);
    CHECK_EQ_I(out[7].note, 10);
    event(s, JIM_EVENT_NOTE_ON, 20, 100, 0, 0);
    event(s, JIM_EVENT_STOP, 0, 0, 0, 0); /* the note waiting goes too */
    CHECK_EQ_I(drain(s, JIM_NOTES_MAX), 1);
    CHECK_EQ_I(out[0].type, JIM_EVENT_STOP);
    CHECK_EQ_I(lift(s, 10), 1); /* forgotten: passed as it came */
    CHECK_EQ_I(out[0].note, 10);
}

/* The twelve values kept with the sound, and back; a bad one refused, the state as it was. */
static void test_save_load(void)
{
    void *s = fresh();
    turn(s, JIM_CHORD_PARAM_INTERVAL_C, -9);
    turn(s, JIM_CHORD_PARAM_VELOCITY_C, -30);
    tap(s, 3);
    turn(s, JIM_CHORD_PARAM_INTERVAL_B, 36);
    uint8_t saved[32];
    const uint32_t n = jim_engine_chord.save(s, saved, sizeof saved);
    CHECK_EQ_I(n, 12);
    CHECK_EQ_I(jim_engine_chord.save(s, saved + 16, 11), 0);
    s = fresh();
    CHECK_EQ_I(jim_engine_chord.load(s, saved, n, 1), 0);
    CHECK_EQ_I(press(s, 60, 100), 5); /* 60 64 67 51 96 */
    CHECK_EQ_I(out[3].note, 51);
    CHECK_EQ_I(out[3].velocity, 70);
    CHECK_EQ_I(out[4].note, 96);
    uint8_t bad[12];
    for (int i = 0; i < 12; i++) {
        bad[i] = saved[i];
    }
    bad[11] = 0; /* a velocity of 0 % */
    s = fresh();
    CHECK_EQ_I(jim_engine_chord.load(s, bad, 12, 1), -1);
    CHECK_EQ_I(jim_engine_chord.load(s, saved, 12, 2), -1);
    CHECK_EQ_I(jim_engine_chord.load(s, saved, 10, 1), -1);
    CHECK_EQ_I(press(s, 60, 100), 3); /* as it started */
}

/* The script: settings turned while notes are held, chords sharing notes, ids, a stop. Each run hashes every event
 * (the chunk's first frame, type, note, velocity, id) and keeps what sounds as the instrument would (a note-off ends
 * every voice of its note and id; a stop all): nothing may be left sounding. */
typedef struct step {
    uint32_t frame;
    jim_event e;
} step;
#define AT(f, t, n, v, p, x) { (f) * 448u, { 0, (t), (n), (v), (p), (x) } }
static const step script[] = {
    AT(1, JIM_EVENT_NOTE_ON, 60, 100, 0, 0),
    AT(2, JIM_EVENT_TURN, 0, 0, JIM_CHORD_PARAM_INTERVAL_C, 11),
    AT(2, JIM_EVENT_TURN, 0, 0, JIM_CHORD_PARAM_VELOCITY_C, -40),
    AT(3, JIM_EVENT_NOTE_ON, 64, 70, 0, 0),
    AT(4, JIM_EVENT_TAP, 0, 0, 3, 0),
    AT(4, JIM_EVENT_TURN, 0, 0, JIM_CHORD_PARAM_INTERVAL_A, -24),
    AT(4, JIM_EVENT_TURN, 0, 0, JIM_CHORD_PARAM_INTERVAL_B, 19),
    AT(5, JIM_EVENT_NOTE_OFF, 60, 0, 0, 0),
    AT(5, JIM_EVENT_NOTE_ON, 67, 127, 0, 0),
    AT(5, JIM_EVENT_NOTE_ON, 71, 30, 0, 9),
    AT(6, JIM_EVENT_TURN, 0, 0, JIM_CHORD_PARAM_VELOCITY_A, -60),
    AT(6, JIM_EVENT_NOTE_ON, 60, 100, 0, 0),
    AT(7, JIM_EVENT_NOTE_OFF, 64, 0, 0, 0),
    AT(7, JIM_EVENT_NOTE_OFF, 71, 0, 0, 9),
    AT(8, JIM_EVENT_TAP, 0, 0, 0, 0),
    AT(8, JIM_EVENT_TURN, 0, 0, JIM_CHORD_PARAM_INTERVAL_D, -3),
    AT(9, JIM_EVENT_NOTE_ON, 48, 90, 0, 0),
    AT(10, JIM_EVENT_NOTE_OFF, 67, 0, 0, 0),
    AT(10, JIM_EVENT_NOTE_OFF, 60, 0, 0, 0),
    AT(11, JIM_EVENT_NOTE_ON, 50, 90, 0, 0),
    AT(12, JIM_EVENT_STOP, 0, 0, 0, 0),
    AT(13, JIM_EVENT_NOTE_ON, 72, 90, 0, 0),
    AT(14, JIM_EVENT_NOTE_OFF, 72, 0, 0, 0),
    AT(14, JIM_EVENT_NOTE_OFF, 48, 0, 0, 0), /* forgotten by the stop: passed as it came */
};
#define SCRIPT_FRAMES (16u * 448u)

static uint32_t run_script(uint32_t chunk, uint32_t max, int with_frames, int *hanging, uint32_t steps)
{
    void *s = fresh();
    uint8_t sounding[128][2] = { { 0 } }; /* [note][id 0, 9] */
    uint32_t hash = TEST_HASH_START, next = 0;
    for (uint32_t done = 0; done < SCRIPT_FRAMES; done += chunk) {
        while (next < steps && script[next].frame <= done) {
            jim_engine_chord.handle_event(s, &script[next++].e);
        }
        jim_event got[JIM_NOTES_MAX];
        const uint32_t k = jim_engine_chord.notes(s, chunk, got, max);
        CHECK(k <= max);
        for (uint32_t i = 0; i < k; i++) {
            const jim_event *e = &got[i];
            const int id = JIM_NOTE_ID(e) == 9;
            CHECK_EQ_I(e->frame, 0);
            if (e->type == JIM_EVENT_NOTE_ON) {
                sounding[e->note][id] = 1;
            } else if (e->type == JIM_EVENT_NOTE_OFF) {
                sounding[e->note][id] = 0;
            } else {
                CHECK_EQ_I(e->type, JIM_EVENT_STOP);
                for (int n = 0; n < 128; n++) {
                    sounding[n][0] = sounding[n][1] = 0;
                }
            }
            const int32_t a = (int32_t)(with_frames ? done : 0u);
            const int32_t b = (int32_t)(e->type | (uint32_t)e->note << 8 | (uint32_t)e->velocity << 16 |
                                        (uint32_t)JIM_NOTE_ID(e) << 24);
            hash = test_hash_stereo(hash, &a, &b, 1);
        }
    }
    *hanging = 0;
    for (int n = 0; n < 128; n++) {
        *hanging += sounding[n][0] + sounding[n][1];
    }
    return hash;
}

static void test_script(void)
{
    int hanging;
    const uint32_t all = sizeof script / sizeof script[0];
    const uint32_t h = run_script(64, JIM_NOTES_MAX, 1, &hanging, all);
    CHECK_EQ_I(hanging, 0);
    CHECK_EQ_I(h, GOLDEN_SCRIPT);
    static const uint32_t chunks[] = { 1, 7, 14, 32 };
    for (unsigned i = 0; i < 4; i++) { /* the same events at the same frames, whatever the chunk */
        CHECK_EQ_I(run_script(chunks[i], JIM_NOTES_MAX, 1, &hanging, all), h);
        CHECK_EQ_I(hanging, 0);
    }
    /* fewer a chunk: later, never other or lost (up to the stop, which drops what still waits) */
    const uint32_t before_stop = 20;
    CHECK_EQ_I(script[before_stop].e.type, JIM_EVENT_STOP);
    const uint32_t order = run_script(64, JIM_NOTES_MAX, 0, &hanging, before_stop);
    static const uint32_t maxes[] = { 1, 2, 5 };
    for (unsigned i = 0; i < 3; i++) {
        CHECK_EQ_I(run_script(64, maxes[i], 0, &hanging, before_stop), order);
    }
}

int main(void)
{
    RUN(test_triad);
    RUN(test_six);
    RUN(test_edges);
    RUN(test_overlap);
    RUN(test_ids);
    RUN(test_queue_and_stop);
    RUN(test_save_load);
    RUN(test_script);
    return test_summary();
}
