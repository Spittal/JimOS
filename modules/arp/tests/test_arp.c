/*
 * The arpeggiator (modules/arp): the order it plays a chord in for each mode and type, note lengths, the trigger
 * pattern's dashes, hold, and the same notes at the same frames at any chunk size and tempo. The golden hash covers
 * the script below; if you change what it plays on purpose, look at the events first (print them), then update
 * GOLDEN_SCRIPT and say why in the commit message.
 */
#include "jim/engines/arp.h"
#include "jim/gfx.h"
#include "jim/ui.h"
#include "support/note_runner.h"
#include "support/test.h"

#define GOLDEN_SCRIPT 0x4ebfefc3u

#define F(n) ((n) * 448u)
#define ON(f, n) { .frame = F(f), .type = JIM_EVENT_NOTE_ON, .note = (n), .velocity = 100 }
#define OFF(f, n) { .frame = F(f), .type = JIM_EVENT_NOTE_OFF, .note = (n) }
#define PARAM(f, p, v) { .frame = F(f), .type = JIM_EVENT_PARAM, .param = (p), .value = (v) }
#define STOP(f) { .frame = F(f), .type = JIM_EVENT_STOP }
/* F(196) = 87808 is inside tick 382, just before the second bar (tick 384 = 88200): keys there start on the bar */
#define BAR2 196u
#define CHOICE(i, n) ((q15)((i) * Q15_MAX / ((n) - 1))) /* what the host sends for the i-th of n choices */

static uint64_t state[512];
static note_run run;

/* The note-ons, in order, from `from` to `to`. */
static unsigned ons(uint8_t *out, unsigned max, uint32_t from, uint32_t to)
{
    unsigned n = 0;
    for (uint32_t i = 0; i < run.count && n < max; i++) {
        if (run.log[i].type == JIM_EVENT_NOTE_ON && run.log[i].frame >= from && run.log[i].frame < to) {
            out[n++] = run.log[i].note;
        }
    }
    return n;
}

static const jim_event chord_events[] = {
    ON(10, 64), ON(10, 60), ON(10, 67), /* pressed E4, C4, G4 */
    OFF(100, 64), OFF(100, 60), OFF(100, 67),
};

static void play(const jim_event *events, unsigned count, uint32_t frames, uint16_t bpm)
{
    const note_script s = { events, count, 0, 0 };
    note_run_go(&run, &jim_engine_arp, state, sizeof state, &s, frames, 64, bpm);
    CHECK_EQ_I(run.errors, 0);
    CHECK_EQ_I(note_run_hanging(&run), 0);
}

static void test_chord(void)
{
    play(chord_events, 6, F(120), 12000);
    /* low to high, a 16th apart (24 ticks), locked to the clock: F(10) = 4480 is inside tick 19, so from the grid's next
     * 16th, tick 24, frame 5513 (5512.5 rounded up) */
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 60, 0), 5513);
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 64, 0), 11025); /* tick 48 */
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 67, 0), 16538); /* tick 72 */
    /* each lasts 12 ticks */
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_OFF, 60, 0), 8269); /* tick 36: 8268.75 */
    uint8_t got[8];
    CHECK_EQ_I(ons(got, 8, 0, 25000), 4);
    CHECK_EQ_I(got[3], 60); /* round again */
    /* the keys up: nothing after */
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 60, F(100) + 1), -1);
}

/* Modes and types: the order of one round. */
static void mode_round(unsigned mode, unsigned type, const uint8_t *want, unsigned count)
{
    jim_event events[8] = {
        PARAM(0, JIM_ARP_PARAM_MODE, CHOICE(mode, 5)),
        PARAM(0, JIM_ARP_PARAM_TYPE, CHOICE(type, 4)),
        ON(BAR2, 64), ON(BAR2, 60), ON(BAR2, 67), /* the round from the bar's first step */
        OFF(BAR2 + 300, 64), OFF(BAR2 + 300, 60), OFF(BAR2 + 300, 67),
    };
    play(events, 8, F(BAR2 + 310), 12000);
    uint8_t got[32];
    const unsigned n = ons(got, count, 0, F(BAR2 + 300));
    CHECK_EQ_I(n, count);
    for (unsigned i = 0; i < n; i++) {
        if (got[i] != want[i]) {
            CHECK_EQ_I(got[i], want[i]);
            test_print("    mode ");
            test_print_int(mode);
            test_print(" type ");
            test_print_int(type);
            test_print(" step ");
            test_print_int(i);
            test_print("\n");
            return;
        }
    }
}

static void test_modes(void)
{
    static const uint8_t none[] = { 60, 64, 67, 60 };
    static const uint8_t once[] = { 60, 64, 67, 79, 60 };          /* the last pressed, G4, an octave up */
    static const uint8_t each[] = { 60, 72, 64, 76, 67, 79, 60 };  /* each with its octave */
    static const uint8_t all1[] = { 60, 64, 67, 72, 76, 79, 48 };
    static const uint8_t each2[] = { 60, 67, 69, 55, 64 };         /* +7 +9 -5 */
    static const uint8_t trig[] = { 64, 60, 67, 64, 64, 60, 67, 64 }; /* order pressed, again every 4 steps */
    mode_round(0, 0, none, 4);
    mode_round(1, 0, once, 5);
    mode_round(2, 0, each, 7);
    mode_round(3, 1, all1, 7);
    mode_round(2, 2, each2, 5);
    mode_round(4, 0, trig, 8);
}

/* A dash: skip waits (no note lost), pause moves on (the note it falls on is left out). */
static void test_dashes(void)
{
    const jim_event skip[] = {
        PARAM(0, JIM_ARP_PARAM_PATTERN, CHOICE(6, 9)), /* x--- */
        ON(BAR2, 60), ON(BAR2, 64), ON(BAR2, 67), /* from the bar's first step */
        OFF(BAR2 + 300, 60), OFF(BAR2 + 300, 64), OFF(BAR2 + 300, 67),
    };
    play(skip, 7, F(BAR2 + 310), 12000);
    uint8_t got[8];
    CHECK_EQ_I(ons(got, 3, 0, F(BAR2 + 300)), 3);
    CHECK_EQ_I(got[0], 60);
    CHECK_EQ_I(got[1], 64);
    CHECK_EQ_I(got[2], 67);
    /* a quarter apart: 96 ticks */
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 64, 0) - note_run_find(&run, JIM_EVENT_NOTE_ON, 60, 0), 22050);
    const jim_event pause[] = {
        PARAM(0, JIM_ARP_PARAM_PATTERN, CHOICE(1, 9)), PARAM(0, JIM_ARP_PARAM_DASH, Q15_MAX), /* x-x- */
        ON(BAR2, 60), ON(BAR2, 64), ON(BAR2, 67), /* from the bar's first step */
        OFF(BAR2 + 300, 60), OFF(BAR2 + 300, 64), OFF(BAR2 + 300, 67),
    };
    play(pause, 8, F(BAR2 + 310), 12000);
    CHECK_EQ_I(ons(got, 3, 0, F(BAR2 + 300)), 3);
    CHECK_EQ_I(got[0], 60);
    CHECK_EQ_I(got[1], 67); /* E4 fell on a dash: left out */
    CHECK_EQ_I(got[2], 64); /* then C4 on a dash, so E4 */
}

/* Hold: the chord stays after its keys go up; the next key with none down starts a new one; hold off stops it. */
static void test_hold(void)
{
    const jim_event events[] = {
        PARAM(0, JIM_ARP_PARAM_HOLD, Q15_MAX),
        ON(10, 60), ON(10, 64), OFF(20, 60), OFF(20, 64),
        ON(100, 70), OFF(110, 70),
        PARAM(200, JIM_ARP_PARAM_HOLD, 0),
    };
    play(events, 8, F(260), 12000);
    CHECK(note_run_find(&run, JIM_EVENT_NOTE_ON, 64, F(50)) > 0);  /* still playing after the keys went up */
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 60, F(101)), -1); /* the new chord is only B-flat */
    CHECK(note_run_find(&run, JIM_EVENT_NOTE_ON, 70, F(150)) > 0);
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 70, F(201)), -1); /* hold off: stopped */
}

/* Swing, length and a mix of everything, as a golden, the same at any chunk size, tempo, and with its own clock. */
static const jim_event script_events[] = {
    PARAM(0, JIM_ARP_PARAM_SWING, 19661),
    PARAM(0, JIM_ARP_PARAM_LENGTH, 32767),
    ON(10, 60), ON(10, 63), ON(10, 67),
    PARAM(60, JIM_ARP_PARAM_MODE, CHOICE(3, 5)),
    PARAM(90, JIM_ARP_PARAM_STEP, CHOICE(5, 8)), /* 1/16T */
    OFF(120, 63), ON(130, 65),
    PARAM(150, JIM_ARP_PARAM_PATTERN, CHOICE(2, 9)),
    PARAM(170, JIM_ARP_PARAM_TYPE, CHOICE(3, 4)),
    OFF(260, 60), OFF(260, 65), OFF(260, 67),
    ON(300, 50), STOP(340),
};

static void test_script(void)
{
    const note_script s = { script_events, sizeof script_events / sizeof script_events[0], 0, 0 };
    note_run_go(&run, &jim_engine_arp, state, sizeof state, &s, F(360), 64, 12000);
    CHECK_EQ_I(run.errors, 0);
    CHECK_EQ_I(note_run_hanging(&run), 0);
    CHECK(run.count > 40);
    const uint32_t h = run.hash;
    CHECK_EQ_I(h, GOLDEN_SCRIPT);
    static const uint32_t chunks[] = { 7, 1, 14, 32 }; /* in the Blackfin simulator one odd size, the first */
    for (unsigned i = 0; i < (TEST_ON_HOST ? 4u : 1u); i++) {
        note_run_go(&run, &jim_engine_arp, state, sizeof state, &s, F(360), chunks[i], 12000);
        CHECK_EQ_I(run.hash, h);
    }
    if (!TEST_ON_HOST) {
        return; /* the rest (its own clock, other tempos, the other sizes): the host's */
    }
    note_run_go(&run, &jim_engine_arp, state, sizeof state, &s, F(360), 64, 0);
    CHECK_EQ_I(run.hash, h);
    const note_script t = { script_events, sizeof script_events / sizeof script_events[0], F(200), 23456 };
    static const uint16_t tempos[] = { 4000, 30000 };
    for (unsigned i = 0; i < 2; i++) {
        note_run_go(&run, &jim_engine_arp, state, sizeof state, &t, F(360), 64, tempos[i]);
        CHECK_EQ_I(run.errors, 0);
        CHECK_EQ_I(note_run_hanging(&run), 0);
        const uint32_t ht = run.hash;
        note_run_go(&run, &jim_engine_arp, state, sizeof state, &t, F(360), 7, tempos[i]);
        CHECK_EQ_I(run.hash, ht);
        note_run_go(&run, &jim_engine_arp, state, sizeof state, &t, F(360), 1, tempos[i]);
        CHECK_EQ_I(run.hash, ht);
    }
}

/* More notes than it holds, and every one of them a different note: nothing hangs. */
static void test_edges(void)
{
    jim_event events[48];
    unsigned n = 0;
    for (unsigned i = 0; i < 20; i++) {
        events[n++] = (jim_event)ON(10, (uint8_t)(40u + i));
    }
    for (unsigned i = 0; i < 20; i++) {
        events[n++] = (jim_event)OFF(200, (uint8_t)(40u + i));
    }
    events[n++] = (jim_event)PARAM(210, JIM_ARP_PARAM_MODE, CHOICE(3, 5));
    events[n++] = (jim_event)ON(220, 120); /* +12 is past 127: left out */
    events[n++] = (jim_event)OFF(300, 120);
    play(events, n, F(320), 30000);
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 40, 0), -1); /* the oldest four went */
    CHECK(note_run_find(&run, JIM_EVENT_NOTE_ON, 44, 0) > 0);
    CHECK(note_run_find(&run, JIM_EVENT_NOTE_ON, 120, F(220)) > 0);
}

/* The song's groove (ADR 0014): swing 16 at 100 holds the "e" and "a" 8 ticks back and plays them softer; at any chunk
 * size the same. The arp, locked to the clock, starts on tick 24: its steps at 24, 48 and 72 fall in sixteenths 1, 2
 * and 3. */
static int velocity_of(uint8_t note)
{
    for (uint32_t i = 0; i < run.count; i++) {
        if (run.log[i].type == JIM_EVENT_NOTE_ON && run.log[i].note == note) {
            return run.log[i].velocity;
        }
    }
    return -1;
}

static void test_groove(void)
{
    jim_groove g;
    jim_groove_resolve(&g, JIM_GROOVE_SWING16, 100);
    note_run_groove = &g;
    play(chord_events, 6, F(120), 12000);
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 60, 0), 7350);  /* tick 24 + 8: 7350.0 */
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 64, 0), 11025); /* tick 48: on time */
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 67, 0), 18375); /* tick 72 + 8: 18375.0 */
    CHECK_EQ_I(velocity_of(60), 88); /* 100 x 112 / 128 */
    CHECK_EQ_I(velocity_of(64), 97); /* 100 x 124 / 128 = 96.9 */
    CHECK_EQ_I(velocity_of(67), 88);
    const uint32_t h = run.hash;
    const note_script s = { chord_events, 6, 0, 0 };
    note_run_go(&run, &jim_engine_arp, state, sizeof state, &s, F(120), 7, 12000);
    CHECK_EQ_I(run.hash, h);
    note_run_go(&run, &jim_engine_arp, state, sizeof state, &s, F(120), 1, 12000);
    CHECK_EQ_I(run.hash, h);
    jim_groove_resolve(&g, JIM_GROOVE_ACCENT, 0); /* none: as without */
    play(chord_events, 6, F(120), 12000);
    CHECK_EQ_I(note_run_find(&run, JIM_EVENT_NOTE_ON, 64, 0), 11025);
    CHECK_EQ_I(velocity_of(64), 100);
    note_run_groove = 0;
}

/* Issue #89 (E327 reversed): every note the arpeggiator plays carries the id of the key it comes from (an MPE
 * controller's), so that key's expression (its bend, its pressure) moves the notes it makes. */
static void test_ids(void)
{
    jim_event events[6] = {
        ON(10, 64), ON(10, 60), ON(10, 67), OFF(100, 64), OFF(100, 60), OFF(100, 67),
    };
    for (unsigned i = 0; i < 6u; i++) {
        events[i].value = (q15)(20 + i % 3u); /* ids 20, 21, 22 */
    }
    play(events, 6, F(120), 12000);
    unsigned notes = 0;
    for (uint32_t i = 0; i < run.count; i++) {
        if (run.log[i].type == JIM_EVENT_NOTE_ON || run.log[i].type == JIM_EVENT_NOTE_OFF) {
            /* issue #89: each note with its key's id (an octave of it too), so the key's expression follows it */
            const unsigned pitch = run.log[i].note % 12u;
            CHECK_EQ_I(JIM_NOTE_ID(&run.log[i]), pitch == 4u ? 20 : pitch == 0u ? 21 : 22);
            notes++;
        }
    }
    CHECK(notes >= 8);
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
    jim_engine_arp.init(state, &config);
    jim_ui_set_safe((jim_rect){ 0, 0, 320, 160 });
}

static void page_send(uint8_t type, uint8_t note, uint8_t param, q15 value)
{
    const jim_event e = { .type = type, .note = note, .velocity = type == JIM_EVENT_KEY ? 1 : 100, .param = param,
                          .value = value };
    jim_engine_arp.handle_event(state, &e);
}

/* Its picture, where the core's blocks leave it room. */
static void page_draw(void)
{
    for (int i = 0; i < 320 * 160; i++) {
        pixels[i] = 0;
    }
    const jim_canvas c = { pixels, 320, 160, 320, 0, 0, 0 };
    jim_ui_begin();
    jim_engine_arp.visual(state, &c, 6, 2, 314, 66);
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
    page_send(JIM_EVENT_PARAM, 0, JIM_ARP_PARAM_MODE, 16383); /* each */
    page_send(JIM_EVENT_PARAM, 0, JIM_ARP_PARAM_TYPE, 21844); /* +7 +9 -5 */
    page_send(JIM_EVENT_NOTE_ON, 60, 0, 0);
    page_send(JIM_EVENT_NOTE_ON, 64, 0, 0);
    page_send(JIM_EVENT_NOTE_ON, 67, 0, 0);
    page_draw();
    CHECK(shows("arp.notes", "12"));
    CHECK(shows("arp.step", "1/16"));
    CHECK(shows("arp.mode", "each"));
    CHECK(shows("arp.type", "+7 +9 -5"));
    CHECK(shows("arp.length", "12 ticks"));
    CHECK(shows("arp.dash", "skip"));
    CHECK(shows("arp.swing", "50%"));
    CHECK(shows("arp.hold", "off"));
    char block[16]; /* a block's words and gauge: 12 ticks is the 12th of 64 */
    CHECK_EQ_I(jim_engine_arp.show(state, JIM_ARP_PARAM_LENGTH, block, sizeof block), 174);
    CHECK(jim_str_equal(block, "12 ticks"));
}

int main(void)
{
    RUN_HOST(test_chord);
    RUN_HOST(test_modes);
    RUN_HOST(test_dashes);
    RUN_HOST(test_hold);
    RUN(test_script);
    RUN_HOST(test_edges);
    RUN_HOST(test_groove);
    RUN_HOST(test_ids);
    RUN(test_page);
    return test_summary();
}
