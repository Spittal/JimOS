/*
 * Twin (modules/twin): the keyboard's halves pick each sequencer's patterns; held, latched, switched in place; step
 * recording and editing; every note ended exactly once; the same notes at the same frames at any chunk size; presets.
 * The golden hash covers what it plays for the script below; if you change what it plays on purpose, look at the
 * events first (print them), then update GOLDEN_SCRIPT and say why in the commit message.
 */
#include "jim/engines/twin.h"
#include "support/note_runner.h"
#include "support/test.h"

#define GOLDEN_SCRIPT 0x57687562u

#define F(n) ((n) * 448u) /* script frames: multiples of 448, delivered alike at every chunk size */
#define ON(f, n) { .frame = F(f), .type = JIM_EVENT_NOTE_ON, .note = (n), .velocity = 100 }
#define OFF(f, n) { .frame = F(f), .type = JIM_EVENT_NOTE_OFF, .note = (n) }
#define SON(f, n) { .frame = F(f), .type = JIM_EVENT_NOTE_ON, .note = (n), .velocity = 90, .param = JIM_NOTE_SHIFT }
#define SOFF(f, n) { .frame = F(f), .type = JIM_EVENT_NOTE_OFF, .note = (n), .param = JIM_NOTE_SHIFT }
#define KEY(f, k, shift) { .frame = F(f), .type = JIM_EVENT_KEY, .param = (k), .velocity = 1, .note = (shift) }
#define PARAM(f, p, v) { .frame = F(f), .type = JIM_EVENT_PARAM, .param = (p), .value = (v) }
#define TURN(f, p, v) { .frame = F(f), .type = JIM_EVENT_TURN, .param = (p), .value = (v) }
#define TAP(f, t) { .frame = F(f), .type = JIM_EVENT_TAP, .param = (t) }
#define STOP(f) { .frame = F(f), .type = JIM_EVENT_STOP }
#define CHOICE(i, n) ((q15)((i) * Q15_MAX / ((n) - 1))) /* what the host sends for the i-th of n choices */

/* The keys at octave 0: a's first pattern is F3 (53), b's first F4 (65). */
#define A(p) ((uint8_t)(53u + (p)))
#define B(p) ((uint8_t)(65u + (p)))

/* 120 BPM: a tick is 229.6875 frames, a 1/16 step 24 ticks; the first frame at or after tick t */
#define TICK(t) ((uint32_t)(((t) * 2296875u + 9999u) / 10000u))

static uint64_t state[1024];
static note_run run;

static void go(const jim_event *events, uint32_t count, uint32_t frames, uint32_t chunk)
{
    const note_script s = { events, count, 0, 0 };
    note_run_go(&run, &jim_engine_twin, state, sizeof state, &s, frames, chunk, 12000);
}

/* Note-ons of `note` from `from` to `to`. */
static unsigned count_on(uint8_t note, uint32_t from, uint32_t to)
{
    unsigned n = 0;
    for (uint32_t i = 0; i < run.count; i++) {
        n += run.log[i].type == JIM_EVENT_NOTE_ON && run.log[i].note == note && run.log[i].frame >= from &&
             run.log[i].frame < to;
    }
    return n;
}

/* Every note's ons and offs alternate (never two starts of one number without an end between). */
static int alternates(void)
{
    uint8_t on[128] = { 0 };
    for (uint32_t i = 0; i < run.count; i++) {
        const jim_event *e = &run.log[i];
        if (e->type == JIM_EVENT_NOTE_ON) {
            if (on[e->note]) {
                return 0;
            }
            on[e->note] = 1;
        } else {
            on[e->note] = 0;
        }
    }
    return 1;
}

/* Held: a1 (C2 on every beat, half a step long) plays from the grid's next step while its key is held. */
static void a_held_key_plays_its_pattern(void)
{
    static const jim_event events[] = { ON(1, A(0)), OFF(100, A(0)) };
    go(events, 2, F(200), 64);
    CHECK_EQ_I(run.errors, 0);
    CHECK_EQ_I(note_run_hanging(&run), 0);
    /* the key at F(1) = 448 (tick 1): the first step on the grid is tick 24 */
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 36, 0), (int32_t)TICK(24));
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_OFF, 36, 0), (int32_t)TICK(36)); /* half a step: 12 ticks */
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 36, TICK(25)), (int32_t)TICK(120)); /* the next beat's */
    /* the key let go at F(100) = 44800, tick 195: nothing from the next step on */
    CHECK_EQ_I(count_on(36, F(100), F(200)), 0);
    CHECK_EQ_I(count_on(36, 0, F(100)), 2);
}

/* Both halves at once: a1's C2 and b1's arpeggio (C4 Eb4 G4 Bb4 ...) start on the same step. */
static void both_halves_play_together(void)
{
    static const jim_event events[] = { ON(1, A(0)), ON(2, B(0)), OFF(150, A(0)), OFF(150, B(0)) };
    go(events, 4, F(200), 64);
    CHECK_EQ_I(run.errors, 0);
    CHECK_EQ_I(note_run_hanging(&run), 0);
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 36, 0), (int32_t)TICK(24));
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 60, 0), (int32_t)TICK(24));
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 63, 0), (int32_t)TICK(48));
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 67, 0), (int32_t)TICK(72));
}

/* Ids: each pattern's notes, on and off, carry the id of the key that plays them, so its expression follows them. */
static void notes_carry_their_keys_id(void)
{
    static const jim_event events[] = {
        { .frame = F(1), .type = JIM_EVENT_NOTE_ON, .note = A(0), .velocity = 100, .value = 7 },
        { .frame = F(2), .type = JIM_EVENT_NOTE_ON, .note = B(0), .velocity = 100, .value = 9 },
        { .frame = F(150), .type = JIM_EVENT_NOTE_OFF, .note = A(0), .value = 7 },
        { .frame = F(150), .type = JIM_EVENT_NOTE_OFF, .note = B(0), .value = 9 },
    };
    go(events, 4, F(200), 64);
    CHECK_EQ_I(run.errors, 0);
    CHECK_EQ_I(note_run_hanging(&run), 0);
    unsigned a = 0, b = 0, wrong = 0;
    for (uint32_t i = 0; i < run.count; i++) {
        const jim_event *e = &run.log[i];
        if (e->type != JIM_EVENT_NOTE_ON && e->type != JIM_EVENT_NOTE_OFF) {
            continue;
        }
        const int is_a = e->note == 36;
        a += is_a;
        b += !is_a;
        wrong += JIM_NOTE_ID(e) != (is_a ? 7u : 9u);
    }
    CHECK(a >= 4);
    CHECK(b >= 4);
    CHECK_EQ_I(wrong, 0);
}

/* Holding a second key of a half takes over in place; letting it go returns to the first, still in time. */
static void a_second_key_takes_over_in_place(void)
{
    /* b1 (8 steps: C4 Eb4 G4 Bb4 C5 Bb4 G4 Eb4) held; b2 (4 steps: C5 G4 Eb4 C4) held over it from F(40) (tick 78)
     * to F(80) (tick 156) */
    static const jim_event events[] = { ON(1, B(0)), ON(40, B(1)), OFF(80, B(1)), OFF(150, B(0)) };
    go(events, 4, F(200), 64);
    CHECK_EQ_I(run.errors, 0);
    CHECK_EQ_I(note_run_hanging(&run), 0);
    /* steps at ticks 24 (C4), 48 (Eb4), 72 (G4); b2 from tick 96 at its 4th step (in place: b1's 4th): C4 */
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 60, TICK(73)), (int32_t)TICK(96));
    /* then b2 wraps: C5 at tick 120, G4 at 144; b1 again from tick 168, at its 7th step: G4, then Eb4 at 192 */
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 72, TICK(97)), (int32_t)TICK(120));
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 67, TICK(121)), (int32_t)TICK(144));
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 67, TICK(145)), (int32_t)TICK(168));
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 63, TICK(169)), (int32_t)TICK(192));
}

/* Latch: a key starts a pattern that plays on after it is let go; the same key again stops it; white's click stops
 * them all; latch off stops what it kept. */
static void latch_keeps_playing(void)
{
    static const jim_event events[] = {
        PARAM(0, JIM_TWIN_PARAM_LATCH, Q15_MAX),
        ON(1, A(0)), OFF(2, A(0)),   /* a1 on */
        ON(3, B(11)), OFF(4, B(11)), /* b12 on */
        ON(100, A(0)), OFF(101, A(0)), /* a1 off */
        TAP(150, JIM_TWIN_TAP_ALL_OFF), /* b12 off */
        ON(200, A(1)), OFF(201, A(1)), /* a2 on */
        PARAM(250, JIM_TWIN_PARAM_LATCH, 0), /* and off with the latch */
    };
    go(events, sizeof events / sizeof events[0], F(300), 64);
    CHECK_EQ_I(run.errors, 0);
    CHECK_EQ_I(note_run_hanging(&run), 0);
    CHECK(count_on(36, F(2), F(100)) >= 2);   /* a1 after its key is up */
    CHECK_EQ_I(count_on(36, F(102), F(200)), 0);
    CHECK(count_on(72, F(4), F(150)) >= 3);   /* b12: C5 and C6 */
    CHECK_EQ_I(count_on(72, F(151), F(300)), 0);
    CHECK_EQ_I(count_on(36, F(201), F(250)), 1); /* a2: C2 (tick 408), C3 (456) */
    CHECK_EQ_I(count_on(48, F(201), F(250)), 1);
    CHECK_EQ_I(count_on(48, F(251), F(300)), 0);
    CHECK_EQ_I(count_on(36, F(251), F(300)), 0);
}

/* Recording: a key picks a3 (cleared to one step by shift + blue), shift + keys write E4 G4, a rest, B4; shift + <
 * removes B4; the cursor goes back, and the encoders edit a step. Played, the steps sound as written. */
static const jim_event record_events[] = {
    ON(0, A(2)), OFF(1, A(2)),                  /* picks a3, the cursor at its first step */
    TURN(2, JIM_TWIN_PARAM_LENGTH, -20),        /* one step */
    SON(3, 64), SOFF(4, 64),                    /* e4 at step 1 */
    SON(5, 67), SOFF(6, 67),                    /* g4 at step 2 */
    KEY(7, JIM_MKEY_RIGHT, 1),                  /* a rest at step 3 */
    SON(8, 71), SOFF(9, 71),                    /* b4 at step 4 */
    KEY(10, JIM_MKEY_LEFT, 1),                  /* removed */
    KEY(11, JIM_MKEY_LEFT, 0), KEY(12, JIM_MKEY_LEFT, 0), /* the cursor at step 2 */
    TURN(13, JIM_TWIN_PARAM_NOTE, 2),           /* g4 -> a4 */
    TURN(14, JIM_TWIN_PARAM_GATE, 1),           /* 3/4 -> full */
    TURN(15, JIM_TWIN_PARAM_VELOCITY, -100),    /* the softest */
    ON(20, A(2)), OFF(200, A(2)),
};

static void recording_writes_steps(void)
{
    go(record_events, sizeof record_events / sizeof record_events[0], F(220), 64);
    CHECK_EQ_I(run.errors, 0);
    CHECK_EQ_I(note_run_hanging(&run), 0);
    /* each recorded key heard while held */
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 64, 0), (int32_t)F(3));
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_OFF, 64, 0), (int32_t)F(4));
    uint8_t saved[1024];
    const uint32_t bytes = jim_engine_twin.save(state, saved, sizeof saved);
    CHECK(bytes > 0);
    /* a1 and a2 are 16 steps each: a3 starts at 2 x 33 */
    CHECK_EQ_I(saved[66], 3);
    CHECK_EQ_I(saved[67], 64);
    CHECK_EQ_I(saved[69], 69);                   /* a4 */
    CHECK_EQ_I(saved[70] >> 5, JIM_TWIN_GATE_FULL);
    CHECK_EQ_I(saved[70] & 31, 0);               /* velocity 3 */
    CHECK_EQ_I(saved[71] & JIM_TWIN_REST, JIM_TWIN_REST);
    /* played from F(20) = 8960, tick 39: e4 at tick 48, a4 at 72 (velocity 3) to 96, the rest, e4 at 120 */
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 64, F(20)), (int32_t)TICK(48));
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 69, F(20)), (int32_t)TICK(72));
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_OFF, 69, F(20)), (int32_t)TICK(96));
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 64, TICK(49)), (int32_t)TICK(120));
    CHECK_EQ_I(count_on(67, F(20), F(220)), 0);
    CHECK_EQ_I(count_on(71, F(20), F(220)), 0);
    for (uint32_t i = 0; i < run.count; i++) {
        if (run.log[i].type == JIM_EVENT_NOTE_ON && run.log[i].note == 69) {
            CHECK_EQ_I(run.log[i].velocity, 3);
        }
    }
}

/* Presets: saved, loaded into a fresh state, saved again: the same bytes; a broken one is refused, changing nothing. */
static void presets_round_trip(void)
{
    go(record_events, sizeof record_events / sizeof record_events[0], F(20), 64);
    static uint8_t saved[1024], again[1024];
    const uint32_t bytes = jim_engine_twin.save(state, saved, sizeof saved);
    CHECK(bytes > 24u && bytes <= 24u + 2u * 24u * 16u);
    CHECK_EQ_I(jim_engine_twin.save(state, saved, 100), 0); /* doesn't fit: nothing */
    static uint64_t other[1024];
    const jim_module_config config = { .max_frames = 64 };
    jim_engine_twin.init(other, &config);
    CHECK_EQ_I(jim_engine_twin.load(other, saved, bytes, 1), 0);
    CHECK_EQ_I(jim_engine_twin.save(other, again, sizeof again), bytes);
    int same = 1;
    for (uint32_t i = 0; i < bytes; i++) {
        same &= saved[i] == again[i];
    }
    CHECK(same);
    CHECK_EQ_I(jim_engine_twin.load(other, saved, bytes - 1u, 1), -1);
    CHECK_EQ_I(jim_engine_twin.load(other, saved, bytes, 2), -1);
    saved[0] = 17;
    CHECK_EQ_I(jim_engine_twin.load(other, saved, bytes, 1), -1);
    saved[0] = 16;
    saved[2] = 0; /* a length of 0 quarters */
    CHECK_EQ_I(jim_engine_twin.load(other, saved, bytes, 1), -1);
    CHECK_EQ_I(jim_engine_twin.save(other, again, sizeof again), bytes); /* as it was */
}

/* The two halves on the same note: each start is ended before the next, so the instrument never loses one. */
static void same_note_on_both_halves(void)
{
    static const jim_event events[] = {
        ON(0, A(3)), OFF(1, A(3)), TURN(2, JIM_TWIN_PARAM_LENGTH, -20), SON(3, 60), SOFF(4, 60), /* a4: c4, 1 step */
        TURN(5, JIM_TWIN_PARAM_GATE, 1),                                                         /* full */
        ON(6, B(3)), OFF(7, B(3)), TURN(8, JIM_TWIN_PARAM_LENGTH, -20), SON(9, 60), SOFF(10, 60), /* b4: c4 */
        TURN(11, JIM_TWIN_PARAM_GATE, 1),
        ON(20, A(3)), ON(21, B(3)), OFF(100, A(3)), OFF(120, B(3)),
    };
    go(events, sizeof events / sizeof events[0], F(160), 64);
    CHECK_EQ_I(run.errors, 0);
    CHECK_EQ_I(note_run_hanging(&run), 0);
    CHECK(alternates());
    CHECK(count_on(60, F(20), F(120)) > 8);
}

/* A long, busy script: keys held and let go across both halves, latch, other step lengths, swing, transposition,
 * recording while it plays, a stop. */
static const jim_event script_events[] = {
    ON(1, A(0)), ON(3, B(2)),
    PARAM(30, JIM_TWIN_PARAM_SWING, CHOICE(15, 26)),       /* 65% */
    ON(50, A(9)), OFF(70, A(9)),                           /* the acid line over the four */
    PARAM(80, JIM_TWIN_PARAM_TRANSPOSE, CHOICE(15, 25)),   /* +3 */
    ON(90, B(6)), OFF(120, B(2)), OFF(140, B(6)),
    PARAM(150, JIM_TWIN_PARAM_STEP, CHOICE(5, 8)),          /* 1/16T */
    SON(160, 72), SOFF(161, 72),                           /* written into b7 while a plays */
    OFF(170, A(0)),
    PARAM(180, JIM_TWIN_PARAM_LATCH, Q15_MAX),
    ON(190, A(8)), OFF(191, A(8)), ON(192, B(7)), OFF(193, B(7)), /* the long notes, latched */
    PARAM(260, JIM_TWIN_PARAM_STEP, CHOICE(7, 8)),          /* 1/32T */
    ON(300, A(10)), OFF(301, A(10)), ON(302, B(10)), OFF(303, B(10)), /* three against seven */
    STOP(400),
    ON(420, B(11)), OFF(440, B(11)), /* latch still on: plays on to the end */
};
static const note_script script = { script_events, sizeof script_events / sizeof script_events[0], 0, 0 };

static void test_golden(void)
{
    note_run_go(&run, &jim_engine_twin, state, sizeof state, &script, F(500), 64, 12000);
    CHECK_EQ_I(run.errors, 0);
    CHECK(alternates());
    CHECK(run.count > 120);
    /* nothing from a's latched patterns after the stop */
    CHECK_EQ_I(count_on(36 + 3, F(401), F(500)), 0);
    CHECK_EQ_I(count_on(43 + 3, F(401), F(500)), 0);
    CHECK_EQ_I(run.hash, GOLDEN_SCRIPT);
}

static void test_chunk_size_invariance(void)
{
    note_run_go(&run, &jim_engine_twin, state, sizeof state, &script, F(500), 64, 12000);
    const uint32_t h = run.hash;
    static const uint32_t chunks[] = { 7, 1, 14, 32 }; /* in the Blackfin simulator one odd size, the first */
    for (unsigned i = 0; i < (TEST_ON_HOST ? 4u : 1u); i++) {
        note_run_go(&run, &jim_engine_twin, state, sizeof state, &script, F(500), chunks[i], 12000);
        CHECK_EQ_I(run.errors, 0);
        CHECK_EQ_I(run.hash, h);
    }
    if (!TEST_ON_HOST) {
        return; /* the rest (its own clock, other tempos, the other sizes): the host's */
    }
    /* its own 120 BPM clock, with no transport, plays the same */
    note_run_go(&run, &jim_engine_twin, state, sizeof state, &script, F(500), 64, 0);
    CHECK_EQ_I(run.hash, h);
    /* other tempos, and a tempo change while it plays: the same at any chunk size, every note ended */
    static const uint16_t tempos[] = { 4000, 9000, 30000 };
    for (unsigned t = 0; t < 3; t++) {
        const note_script s = { script_events, script.count, F(250), tempos[(t + 1u) % 3u] };
        note_run_go(&run, &jim_engine_twin, state, sizeof state, &s, F(500), 64, tempos[t]);
        CHECK_EQ_I(run.errors, 0);
        CHECK(alternates());
        const uint32_t ht = run.hash;
        note_run_go(&run, &jim_engine_twin, state, sizeof state, &s, F(500), 7, tempos[t]);
        CHECK_EQ_I(run.hash, ht);
        note_run_go(&run, &jim_engine_twin, state, sizeof state, &s, F(500), 1, tempos[t]);
        CHECK_EQ_I(run.hash, ht);
    }
}

/* Keys at other octaves fold onto the keyboard's 24: two octaves up is the same key; the stop ends every note. */
static void octaves_and_stop(void)
{
    static const jim_event events[] = { ON(1, (uint8_t)(A(0) + 24)), STOP(60) };
    go(events, 2, F(100), 64);
    CHECK_EQ_I(run.errors, 0);
    CHECK_EQ_I(note_run_hanging(&run), 0);
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 36, 0), (int32_t)TICK(24));
    CHECK_EQ_I(count_on(36, F(60), F(100)), 0);
}

int main(void)
{
    CHECK(jim_engine_twin.state_size <= sizeof state);
    RUN_HOST(a_held_key_plays_its_pattern);
    RUN_HOST(both_halves_play_together);
    RUN_HOST(notes_carry_their_keys_id);
    RUN_HOST(a_second_key_takes_over_in_place);
    RUN_HOST(latch_keeps_playing);
    RUN_HOST(recording_writes_steps);
    RUN_HOST(presets_round_trip);
    RUN_HOST(same_note_on_both_halves);
    RUN(test_golden);
    RUN(test_chunk_size_invariance);
    RUN_HOST(octaves_and_stop);
    return test_summary();
}
