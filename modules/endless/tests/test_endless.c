/*
 * Endless (modules/endless): recording from the keyboard, playing on the clock's ticks, and the same notes at the same
 * frames at any chunk size. The golden hash covers what it plays for the script below; if you change what it plays on
 * purpose, look at the events first (print them), then update GOLDEN_SCRIPT and say why in the commit message.
 */
#include "jim/engines/endless.h"
#include "jim/gfx.h"
#include "jim/ui.h"
#include "support/note_runner.h"
#include "support/test.h"

#define GOLDEN_SCRIPT 0xf4f0ae8bu

#define F(n) ((n) * 448u) /* script frames: multiples of 448, delivered alike at every chunk size */
#define ON(f, n) { .frame = F(f), .type = JIM_EVENT_NOTE_ON, .note = (n), .velocity = 100 }
#define OFF(f, n) { .frame = F(f), .type = JIM_EVENT_NOTE_OFF, .note = (n) }
#define SON(f, n) { .frame = F(f), .type = JIM_EVENT_NOTE_ON, .note = (n), .velocity = 90, .param = JIM_NOTE_SHIFT }
#define SOFF(f, n) { .frame = F(f), .type = JIM_EVENT_NOTE_OFF, .note = (n), .param = JIM_NOTE_SHIFT }
#define KEY(f, k, shift) { .frame = F(f), .type = JIM_EVENT_KEY, .param = (k), .velocity = 1, .note = (shift) }
#define PARAM(f, p, v) { .frame = F(f), .type = JIM_EVENT_PARAM, .param = (p), .value = (v) }
#define TURN(f, p, v) { .frame = F(f), .type = JIM_EVENT_TURN, .param = (p), .value = (v) }
#define STOP(f) { .frame = F(f), .type = JIM_EVENT_STOP }

static uint64_t state[2048];
static note_run run;

/* C4 E4 G4 (held for two steps), a rest, C5; D5 stored and deleted. Then D4 plays it a tone up for a while, swing
 * and a pattern change, hold, and a stop. */
static const jim_event script_events[] = {
    SON(0, 60), SOFF(1, 60),
    SON(2, 64), SOFF(3, 64),
    SON(4, 67), KEY(5, JIM_MKEY_RIGHT, 1), SOFF(6, 67),
    KEY(7, JIM_MKEY_RIGHT, 1),
    SON(8, 72), SOFF(9, 72),
    SON(10, 74), SOFF(11, 74), KEY(12, JIM_MKEY_LEFT, 1),
    ON(20, 62),
    PARAM(120, JIM_ENDLESS_PARAM_SWING, 19661), /* 65% */
    PARAM(160, JIM_ENDLESS_PARAM_PATTERN, 4096), /* the 2nd of 9: x.x. */
    TURN(180, JIM_ENDLESS_PARAM_ROTATE, 1),
    OFF(300, 62),
    PARAM(320, JIM_ENDLESS_PARAM_HOLD, Q15_MAX),
    ON(400, 60), OFF(410, 60),
    ON(600, 67), /* while it holds: a new key transposes it */
    OFF(610, 67),
    STOP(700),
};
static const note_script script = { script_events, sizeof script_events / sizeof script_events[0], 0, 0 };

static void test_record_and_play(void)
{
    note_run_go(&run, &jim_engine_endless, state, sizeof state, &script, F(800), 64, 12000);
    CHECK_EQ_I(run.errors, 0);
    CHECK_EQ_I(note_run_hanging(&run), 0);
    /* recording lets each key be heard while it's held */
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 60, 0), 0);
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_OFF, 60, 0), F(1));
    /* six steps: C4 E4 G4 tie rest C5 */
    uint8_t saved[64];
    CHECK_EQ_I(jim_engine_endless.save(state, saved, sizeof saved), 13);
    CHECK_EQ_I(saved[0], 6);
    CHECK_EQ_I(saved[1], 60);
    CHECK_EQ_I(saved[2], 90);
    CHECK_EQ_I(saved[7], JIM_ENDLESS_TIE);
    CHECK_EQ_I(saved[9], JIM_ENDLESS_REST);
    CHECK_EQ_I(saved[11], 72);
    /* D4 at F(20) = 8960, inside tick 39 (229.6875 frames each); locked to the clock, it starts on the next 16th of
     * the grid, tick 48, at frame 11025: C4 a tone up, then E4 up a tone 24 ticks (a 16th) later, at tick 72: frame
     * 16538 (16537.5, the first frame at or after) */
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 62, F(20)), 11025);
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 66, F(20)), 16538);
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_OFF, 62, F(20)), 16538);
    /* G4 holds through the tie: its end is two steps on, where the rest starts (tick 96 + 48 = 144) */
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 69, F(20)), 22050);
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_OFF, 69, F(20)), 33075);
    /* hold: C4 released at F(410), still playing at F(450) */
    const int32_t after = note_run_find(&run, JIM_EVENT_NOTE_ON, 60, F(411));
    CHECK(after > (int32_t)F(411) && after < (int32_t)F(600));
    /* G4 while held: a fifth up */
    int fifth = 0;
    static const uint8_t up[] = { 67, 71, 74, 79 }; /* C4 E4 G4 C5, a fifth up */
    for (unsigned i = 0; i < 4; i++) {
        const int32_t at = note_run_find(&run, JIM_EVENT_NOTE_ON, up[i], F(600));
        fifth += at > 0 && at < (int32_t)F(700);
    }
    CHECK(fifth > 0);
    /* nothing after the stop */
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 60, F(701)), -1);
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 67, F(701)), -1);
    CHECK_EQ_I(run.hash, GOLDEN_SCRIPT);
}

static void test_chunk_size_invariance(void)
{
    note_run_go(&run, &jim_engine_endless, state, sizeof state, &script, F(800), 64, 12000);
    const uint32_t h = run.hash;
    static const uint32_t chunks[] = { 7, 1, 14, 32 }; /* in the Blackfin simulator one odd size, the first */
    for (unsigned i = 0; i < (TEST_ON_HOST ? 4u : 1u); i++) {
        note_run_go(&run, &jim_engine_endless, state, sizeof state, &script, F(800), chunks[i], 12000);
        CHECK_EQ_I(run.errors, 0);
        CHECK_EQ_I(run.hash, h);
    }
    if (!TEST_ON_HOST) {
        return; /* the rest (its own clock, other tempos, the other sizes): the host's */
    }
    /* its own 120 BPM clock, before there is a clock slot, plays the same */
    note_run_go(&run, &jim_engine_endless, state, sizeof state, &script, F(800), 64, 0);
    CHECK_EQ_I(run.hash, h);
}

/* Other tempos, a tempo change while it plays, and random order: the same at any chunk size. */
static const jim_event random_events[] = {
    SON(0, 60), SOFF(1, 60), SON(2, 64), SOFF(3, 64), SON(4, 67), SOFF(5, 67), SON(6, 71), SOFF(7, 71),
    PARAM(10, JIM_ENDLESS_PARAM_DIRECTION, Q15_MAX), /* random */
    PARAM(11, JIM_ENDLESS_PARAM_STEP, 9362),         /* the 3rd of 8: 1/8 */
    ON(20, 62), OFF(600, 62),
};

static void test_tempo_and_random(void)
{
    const note_script s = { random_events, sizeof random_events / sizeof random_events[0], F(250), 17345 };
    static const uint16_t tempos[] = { 4000, 9000, 30000 };
    for (unsigned t = 0; t < 3; t++) {
        note_run_go(&run, &jim_engine_endless, state, sizeof state, &s, F(700), 64, tempos[t]);
        CHECK_EQ_I(run.errors, 0);
        CHECK_EQ_I(note_run_hanging(&run), 0);
        CHECK(run.count > 20);
        const uint32_t h = run.hash;
        note_run_go(&run, &jim_engine_endless, state, sizeof state, &s, F(700), 7, tempos[t]);
        CHECK_EQ_I(run.hash, h);
        note_run_go(&run, &jim_engine_endless, state, sizeof state, &s, F(700), 1, tempos[t]);
        CHECK_EQ_I(run.hash, h);
    }
}

/* 128 steps at most; deleting from nothing; a sequence of rests plays nothing; stop leaves nothing on. */
static void test_edges(void)
{
    static jim_event events[300];
    unsigned n = 0;
    for (unsigned i = 0; i < 130; i++) {
        events[n++] = (jim_event)SON(i, (uint8_t)(48u + i % 24u));
        events[n++] = (jim_event)SOFF(i, (uint8_t)(48u + i % 24u));
    }
    const note_script full = { events, n, 0, 0 };
    note_run_go(&run, &jim_engine_endless, state, sizeof state, &full, F(140), 64, 12000);
    uint8_t saved[300];
    CHECK_EQ_I(jim_engine_endless.save(state, saved, sizeof saved), 1 + 2 * 128);
    CHECK_EQ_I(note_run_hanging(&run), 0);
    CHECK_EQ_I(jim_engine_endless.save(state, saved, 10), 0); /* doesn't fit: nothing */

    static const jim_event rests[] = {
        KEY(0, JIM_MKEY_LEFT, 1), /* delete from nothing */
        KEY(1, JIM_MKEY_RIGHT, 1), KEY(2, JIM_MKEY_RIGHT, 1),
        ON(4, 60), OFF(100, 60),
    };
    const note_script r = { rests, sizeof rests / sizeof rests[0], 0, 0 };
    note_run_go(&run, &jim_engine_endless, state, sizeof state, &r, F(120), 64, 12000);
    CHECK_EQ_I(run.count, 0);
    CHECK_EQ_I(run.errors, 0);

    static const jim_event playing_stop[] = { SON(0, 60), SOFF(1, 60), ON(2, 60), STOP(30) };
    const note_script p = { playing_stop, 4, 0, 0 };
    note_run_go(&run, &jim_engine_endless, state, sizeof state, &p, F(60), 64, 12000);
    CHECK(run.count > 4);
    CHECK_EQ_I(note_run_hanging(&run), 0);
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_OFF, 60, F(30)), F(30));
}

/* Its steps saved and loaded into a fresh state play the same. */
static void test_save_load(void)
{
    note_run_go(&run, &jim_engine_endless, state, sizeof state, &script, F(20), 64, 12000);
    uint8_t saved[300];
    const uint32_t bytes = jim_engine_endless.save(state, saved, sizeof saved);
    static const jim_event play[] = { ON(0, 60), OFF(50, 60) };
    const note_script p = { play, 2, 0, 0 };
    static uint64_t other[2048];
    note_run_go(&run, &jim_engine_endless, other, sizeof other, &p, F(60), 64, 12000); /* empty: nothing */
    CHECK_EQ_I(run.count, 0);
    CHECK_EQ_I(jim_engine_endless.load(other, saved, bytes, 2), -1); /* a version it doesn't know */
    CHECK_EQ_I(jim_engine_endless.load(other, saved, bytes, 0), -1); /* nor none */
    CHECK_EQ_I(jim_engine_endless.load(other, saved, 3, 1), -1);     /* short */
    /* note_run_go clears and inits the state, so load in between by hand: init, load, then play */
    jim_module_config config = { .max_frames = 64 };
    for (unsigned i = 0; i < sizeof other / sizeof other[0]; i++) {
        other[i] = 0;
    }
    jim_engine_endless.init(other, &config);
    CHECK_EQ_I(jim_engine_endless.load(other, saved, bytes, 1), 0);
    CHECK_EQ_I(jim_engine_endless.save(other, saved + 150, 150), bytes);
    for (uint32_t i = 0; i < bytes; i++) {
        CHECK_EQ_I(saved[150 + i], saved[i]);
    }
}

/* Crank (shift + blue): a step a detent, by hand, each a step long. */
static void test_crank(void)
{
    static const jim_event events[] = {
        SON(0, 60), SOFF(1, 60), SON(2, 62), SOFF(3, 62),
        TURN(10, JIM_ENDLESS_PARAM_CRANK, 1), TURN(30, JIM_ENDLESS_PARAM_CRANK, 1), TURN(50, JIM_ENDLESS_PARAM_CRANK, -1),
    };
    const note_script s = { events, sizeof events / sizeof events[0], 0, 0 };
    note_run_go(&run, &jim_engine_endless, state, sizeof state, &s, F(80), 64, 12000);
    CHECK_EQ_I(run.errors, 0);
    CHECK_EQ_I(note_run_hanging(&run), 0);
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 60, F(10)), F(10));
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 62, F(30)), F(30));
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 60, F(50)), F(50)); /* back: the step before the last played */
}

/* Chords (the owner, 2026-12-03): keys pressed together while recording are one step, which moves on only when every
 * key is let go; each key is heard while held; playing sounds a step's notes together. */
static const jim_event chord_events[] = {
    SON(0, 60), SON(1, 64), SON(2, 67), SOFF(3, 64), SOFF(4, 60), SOFF(5, 67), /* C E G */
    SON(6, 62), SOFF(7, 62),                                                  /* D */
    SON(8, 65), SON(9, 69), SOFF(10, 65), SON(11, 72), SOFF(12, 69), SOFF(13, 72), /* F A, then C5 while A is held */
    SON(14, 48), SON(15, 50), SON(16, 52), SON(17, 53), SON(18, 55),          /* five: the fifth isn't stored */
    SOFF(19, 48), SOFF(19, 50), SOFF(19, 52), SOFF(19, 53), SOFF(19, 55),
    ON(30, 60), OFF(200, 60),
};

static void test_chords(void)
{
    const note_script script_c = { chord_events, sizeof chord_events / sizeof chord_events[0], 0, 0 };
    note_run_go(&run, &jim_engine_endless, state, sizeof state, &script_c, F(260), 64, 12000);
    CHECK_EQ_I(run.errors, 0);
    CHECK_EQ_I(note_run_hanging(&run), 0);
    /* each key heard while it is held */
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 64, 0), F(1));
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_OFF, 64, 0), F(3));
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_OFF, 67, 0), F(5));
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 55, 0), -1); /* the fifth key: neither stored nor heard */
    /* four steps: C E G, D, F A C5, and the four of the last chord */
    uint8_t saved[64];
    static const uint8_t want[] = { 4, 0x80 | 60, 0x80 | 64, 67, 90, 62, 90, 0x80 | 65, 0x80 | 69, 72, 90,
                                    0x80 | 48, 0x80 | 50, 0x80 | 52, 53, 90 };
    CHECK_EQ_I(jim_engine_endless.save(state, saved, sizeof saved), sizeof want);
    for (unsigned i = 0; i < sizeof want; i++) {
        CHECK_EQ_I(saved[i], want[i]);
    }
    CHECK_EQ_I(jim_engine_endless.save(state, saved, sizeof want - 1u), 0); /* doesn't fit: nothing */
    /* played: the chord's three notes at the same frame, all ended where D starts */
    const int32_t chord = note_run_find(&run, JIM_EVENT_NOTE_ON, 60, F(30));
    CHECK(chord > (int32_t)F(30));
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 64, F(30)), chord);
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 67, F(30)), chord);
    const int32_t d = note_run_find(&run, JIM_EVENT_NOTE_ON, 62, F(30));
    CHECK(d > chord);
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_OFF, 60, F(30)), d);
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_OFF, 64, F(30)), d);
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_OFF, 67, F(30)), d);
    const int32_t f = note_run_find(&run, JIM_EVENT_NOTE_ON, 65, F(30));
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 69, F(30)), f);
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 72, F(30)), f);
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 53, F(30)), note_run_find(&run, JIM_EVENT_NOTE_ON, 48, F(30)));
    /* the same at any chunk size */
    const uint32_t h = run.hash;
    note_run_go(&run, &jim_engine_endless, state, sizeof state, &script_c, F(260), 7, 12000);
    CHECK_EQ_I(run.hash, h);

    /* saved and loaded: the same steps; a chord too long or cut short is refused */
    static uint64_t other[2048];
    jim_module_config config = { .max_frames = 64 };
    for (unsigned i = 0; i < sizeof other / sizeof other[0]; i++) {
        other[i] = 0;
    }
    jim_engine_endless.init(other, &config);
    CHECK_EQ_I(jim_engine_endless.load(other, want, sizeof want, 1), 0);
    CHECK_EQ_I(jim_engine_endless.save(other, saved, sizeof saved), sizeof want);
    for (unsigned i = 0; i < sizeof want; i++) {
        CHECK_EQ_I(saved[i], want[i]);
    }
    static const uint8_t five[] = { 1, 0x80 | 60, 0x80 | 62, 0x80 | 64, 0x80 | 65, 67, 90 };
    CHECK_EQ_I(jim_engine_endless.load(other, five, sizeof five, 1), -1);
    CHECK_EQ_I(jim_engine_endless.load(other, want, sizeof want - 1u, 1), -1);
    CHECK_EQ_I(jim_engine_endless.save(other, saved, sizeof saved), sizeof want); /* refused: untouched */
}

/* A tie while a chord is held: the chord lasts a step longer. */
static void test_chord_tie(void)
{
    static const jim_event events[] = {
        SON(0, 60), SON(1, 64), KEY(2, JIM_MKEY_RIGHT, 1), SOFF(3, 60), SOFF(3, 64),
        SON(4, 62), SOFF(5, 62),
        ON(10, 60), OFF(100, 60),
    };
    const note_script s = { events, sizeof events / sizeof events[0], 0, 0 };
    note_run_go(&run, &jim_engine_endless, state, sizeof state, &s, F(120), 64, 12000);
    CHECK_EQ_I(run.errors, 0);
    CHECK_EQ_I(note_run_hanging(&run), 0);
    const int32_t on = note_run_find(&run, JIM_EVENT_NOTE_ON, 60, F(10));
    const int32_t d = note_run_find(&run, JIM_EVENT_NOTE_ON, 62, F(10));
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 64, F(10)), on);
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_OFF, 64, F(10)), d);
    CHECK(d - on > 2 * 24 * 229 && d - on < 2 * 24 * 230); /* two 16ths: 48 ticks of 229.6875 frames */
}

/* The song's groove (ADR 0014): it changes what endless plays, the same at any chunk size; at amount 0, nothing. */
static void test_groove(void)
{
    note_run_go(&run, &jim_engine_endless, state, sizeof state, &script, F(800), 64, 12000);
    const uint32_t straight = run.hash;
    static jim_groove g;
    for (uint8_t type = 0; type < JIM_GROOVE_TYPES; type++) {
        jim_groove_resolve(&g, type, type & 1u ? -70 : 100);
        note_run_groove = &g;
        note_run_go(&run, &jim_engine_endless, state, sizeof state, &script, F(800), 64, 12000);
        CHECK_EQ_I(run.errors, 0);
        CHECK_EQ_I(note_run_hanging(&run), 0);
        const uint32_t h = run.hash;
        CHECK(h != straight);
        note_run_go(&run, &jim_engine_endless, state, sizeof state, &script, F(800), 7, 12000);
        CHECK_EQ_I(run.hash, h);
        note_run_go(&run, &jim_engine_endless, state, sizeof state, &script, F(800), 1, 12000);
        CHECK_EQ_I(run.hash, h);
    }
    jim_groove_resolve(&g, JIM_GROOVE_HUMAN, 0);
    note_run_go(&run, &jim_engine_endless, state, sizeof state, &script, F(800), 64, 12000);
    CHECK_EQ_I(run.hash, straight);
    note_run_groove = 0;
}

/* E327: a key heard while recording passes through with its id (an MPE controller's note: the instrument hears its
 * own expression); issue #89: the notes the sequence plays have the id of the key playing it, so that key's
 * expression moves them. A stop ends a held key with its id too. */
#define ID_ON(f, n, id, shift) { .frame = F(f), .type = JIM_EVENT_NOTE_ON, .note = (n), .velocity = 90, \
                                 .param = (shift) ? JIM_NOTE_SHIFT : 0, .value = (id) }
#define ID_OFF(f, n, id, shift) { .frame = F(f), .type = JIM_EVENT_NOTE_OFF, .note = (n), \
                                  .param = (shift) ? JIM_NOTE_SHIFT : 0, .value = (id) }
static const jim_event id_events[] = {
    ID_ON(0, 60, 9, 1), ID_OFF(1, 60, 9, 1), ID_ON(2, 64, 10, 1), ID_OFF(3, 64, 10, 1),
    ID_ON(20, 62, 11, 0), ID_OFF(300, 62, 11, 0),
    ID_ON(320, 67, 12, 1), STOP(330),
};

static void test_ids(void)
{
    const note_script s = { id_events, sizeof id_events / sizeof id_events[0], 0, 0 };
    note_run_go(&run, &jim_engine_endless, state, sizeof state, &s, F(400), 64, 12000);
    CHECK_EQ_I(run.errors, 0);
    CHECK_EQ_I(note_run_hanging(&run), 0);
    unsigned kept = 0, made = 0;
    for (uint32_t i = 0; i < run.count; i++) {
        const jim_event *e = &run.log[i];
        if (e->type != JIM_EVENT_NOTE_ON && e->type != JIM_EVENT_NOTE_OFF) {
            continue;
        }
        if (e->frame < F(4)) { /* the keys recorded, heard as played: 60 with 9, 64 with 10 */
            CHECK_EQ_I(JIM_NOTE_ID(e), e->note == 60 ? 9 : 10);
            kept++;
        } else if (e->frame < F(300) + 64u) { /* the sequence, a tone up: with the id of the key playing it */
            CHECK_EQ_I(JIM_NOTE_ID(e), 11);
            made++;
        } else if (e->note == 67) { /* the key held at the stop: on and off with its id */
            CHECK_EQ_I(JIM_NOTE_ID(e), 12);
            kept++;
        }
    }
    CHECK_EQ_I(kept, 6);
    CHECK(made >= 4);
}

/* ---- its page: drawn, and read back through the UI kit's record (what `expect ui` sees) ---- */

static jim_rgb565 pixels[320 * 160];

/* A fresh one with the transport's state as the core starts it (120 BPM in 4/4, no ticks). */
static void page_start(void)
{
    static jim_transport_status song;
    static const jim_transport_service transport = JIM_TRANSPORT_QUIET(&song);
    for (unsigned i = 0; i < sizeof state / sizeof state[0]; i++) {
        state[i] = 0;
    }
    song = (jim_transport_status){ .tempo_x100 = 12000, .rate_q16 = 65536, .clock = { .beats_per_bar = 4 } };
    const jim_module_config config = { .max_frames = 64, .transport = &transport };
    jim_engine_endless.init(state, &config);
    jim_ui_set_safe((jim_rect){ 0, 0, 320, 160 });
}

static void page_send(uint8_t type, uint8_t note, uint8_t param, q15 value)
{
    const jim_event e = { .type = type, .note = note, .velocity = type == JIM_EVENT_KEY ? 1 : 100, .param = param,
                          .value = value };
    jim_engine_endless.handle_event(state, &e);
}

/* Its picture, where the core's blocks leave it room. */
static void page_draw(void)
{
    for (int i = 0; i < 320 * 160; i++) {
        pixels[i] = 0;
    }
    const jim_canvas c = { pixels, 320, 160, 320, 0, 0, 0 };
    jim_ui_begin();
    jim_engine_endless.visual(state, &c, 6, 2, 314, 66);
}

static int shows(const char *name, const char *want)
{
    const jim_ui_item *item = jim_ui_find(name);
    const char *got = item ? item->value : "(none)";
    if (!jim_str_equal(got, want)) {
        test_print("     ");
        test_print(name);
        test_print(": got ");
        test_print(got);
        test_print(", wanted ");
        test_print(want);
        test_print("\n");
        return 0;
    }
    return 1;
}

static void test_page(void)
{
    page_start();
    page_draw();
    CHECK(shows("endless.steps", "0/128"));
    CHECK(shows("endless.state", "empty"));
    CHECK(shows("endless.step", "1/16"));
    static const uint8_t tune[] = { 60, 62, 64, 65, 67, 69, 71, 72, 71, 67, 64, 62 };
    for (unsigned i = 0; i < sizeof tune; i++) {
        page_send(JIM_EVENT_NOTE_ON, tune[i], JIM_NOTE_SHIFT, 0);
        if (i == 7) {
            page_send(JIM_EVENT_KEY, 0, JIM_MKEY_RIGHT, 0); /* C5 held two steps */
        }
        page_send(JIM_EVENT_NOTE_OFF, tune[i], JIM_NOTE_SHIFT, 0);
    }
    page_send(JIM_EVENT_PARAM, 0, JIM_ENDLESS_PARAM_SWING, 19661);
    page_send(JIM_EVENT_PARAM, 0, JIM_ENDLESS_PARAM_PATTERN, 8192); /* the 3rd: x... */
    page_send(JIM_EVENT_PARAM, 0, JIM_ENDLESS_PARAM_HOLD, Q15_MAX);
    page_draw();
    CHECK(shows("endless.steps", "13/128"));
    CHECK(shows("endless.swing", "65%"));
    CHECK(shows("endless.pattern", "x..."));
    CHECK(shows("endless.hold", "on"));
    CHECK(shows("endless.state", "stopped"));
    char block[16]; /* a block's words and gauge: swing 65% is 600 of 1000 along 50-75% */
    CHECK_EQ_I(jim_engine_endless.show(state, JIM_ENDLESS_PARAM_SWING, block, sizeof block), 600);
    CHECK(jim_str_equal(block, "65%"));
    jim_engine_endless.show(state, JIM_ENDLESS_PARAM_CRANK, block, sizeof block);
    CHECK(jim_str_equal(block, "1 of 13"));
    page_send(JIM_EVENT_NOTE_ON, 62, 0, 0);
    page_draw();
    CHECK(shows("endless.state", "d4 playing"));
}

int main(void)
{
    RUN(test_record_and_play);
    RUN(test_chunk_size_invariance);
    RUN_HOST(test_tempo_and_random);
    RUN_HOST(test_edges);
    RUN_HOST(test_save_load);
    RUN_HOST(test_crank);
    RUN_HOST(test_chords);
    RUN_HOST(test_chord_tie);
    RUN_HOST(test_groove);
    RUN_HOST(test_ids);
    RUN(test_page);
    return test_summary();
}
