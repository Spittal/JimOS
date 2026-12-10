/*
 * The shared voice (jim/dsp/voice.h) and pitch (jim/dsp/pitch.h): exact definitions against 64-bit references,
 * edges, the envelope's measured times, and the play modes' rules on note sequences.
 */
#include "jim/dsp/osc_sine.h"
#include "jim/dsp/pitch.h"
#include "jim/dsp/voice.h"
#include "support/test.h"

/* ---- pitch ---- */

/* Whole notes are the note table. */
static uint32_t reference_pitch_increment(int32_t p)
{
    p = p < 0 ? 0 : p > JIM_PITCH_MAX ? JIM_PITCH_MAX : p;
    return jim_note_to_increment((uint8_t)(p >> 8));
}

#define PITCH_HASH 0xbf871205u /* FNV-1a of every pitch's increment: the same on the host and the Blackfin */

/* Every pitch: whole notes are the note table, the result never falls as the pitch rises, and the whole sweep
 * hashes the same everywhere (the host checks each value against the 64-bit definition: test_pitch_reference). */
static void test_pitch_exact(void)
{
    uint32_t previous = 0, hash = TEST_HASH_START;
    for (int32_t p = -600; p <= JIM_PITCH_MAX + 600; p++) {
        const uint32_t got = jim_pitch_increment(p);
        hash = test_hash_stereo(hash, (const int32_t *)&got, (const int32_t *)&got, 1);
        const int32_t c = p < 0 ? 0 : p > JIM_PITCH_MAX ? JIM_PITCH_MAX : p;
        if ((c & 255) == 0) {
            CHECK_EQ_I(got, reference_pitch_increment(c));
        }
        CHECK(got >= previous);
        previous = got;
    }
    if (hash != PITCH_HASH) {
        test_print("     pitch hash ");
        test_print_hex(hash);
        test_print("\n");
    }
    CHECK(hash == PITCH_HASH);
    CHECK_EQ_I(jim_pitch_increment(-1), jim_note_to_increment(0));
    CHECK_EQ_I(jim_pitch_increment(1 << 30), jim_note_to_increment(127));
    CHECK_EQ_I(jim_pitch_increment(INT32_MIN), jim_note_to_increment(0));
}

#ifdef JIM_TEST_HOST
#include <math.h>

/* The fraction tables are round(2^(j/192) * 2^15) and round(2^(j/3072) * 2^15); with them the 64-bit product is the
 * definition, and the result is within 0.1 cent of equal temperament from A4 = 440 Hz (above the lowest notes,
 * where the increment is small). */
static void test_pitch_reference(void)
{
    double worst = 0.0;
    for (int32_t p = 0; p <= JIM_PITCH_MAX; p++) {
        const uint32_t inc = jim_note_to_increment((uint8_t)(p >> 8));
        const uint64_t coarse = (uint64_t)llround(pow(2.0, ((p >> 4) & 15) / 192.0) * 32768.0);
        const uint64_t fine = (uint64_t)llround(pow(2.0, (p & 15) / 3072.0) * 32768.0);
        const uint64_t f = (coarse * fine + 16384u) >> 15;
        CHECK_EQ_I(jim_pitch_increment(p), (uint32_t)(((uint64_t)inc * f) >> 15));
        if (p >= 24 * 256) {
            const double want = 440.0 * pow(2.0, (p / 256.0 - 69.0) / 12.0) * 4294967296.0 / 44100.0;
            const double cents = fabs(1200.0 * log2(jim_pitch_increment(p) / want));
            worst = cents > worst ? cents : worst;
        }
    }
    CHECK(worst < 0.1);
}
#endif

/* ---- the knob tables' interpolation ---- */

static int32_t reference_interp(const int32_t *t, int32_t v)
{
    v = v < 0 ? 0 : v;
    const int64_t d = (int64_t)t[(v >> 8) + 1] - t[v >> 8];
    int64_t scaled = d * (v & 255);
    int64_t q = scaled / 256;
    if (scaled % 256 != 0 && scaled < 0) {
        q--; /* floor */
    }
    return (int32_t)(t[v >> 8] + q);
}

/* Steep and alternating steps (up to 2 x 10^9, near the 2^31 the definition allows between neighbours), flat runs:
 * every knob value against the 64-bit floor. */
static void test_interp_exact(void)
{
    static int32_t table[129];
    for (int i = 0; i < 129; i++) {
        switch (i % 4) {
        case 0: table[i] = 1000000000 - i * 7919; break;
        case 1: table[i] = -1000000000 + i * 104729; break;
        case 2: table[i] = 999999999 - i; break;
        default: table[i] = table[i - 1]; break;
        }
    }
    table[0] = 0;
    table[128] = -1000000000;
    for (int32_t v = -5; v <= Q15_MAX; v++) {
        CHECK_EQ_I(jim_curve_knob_interp(table, (q15)v), reference_interp(table, v));
    }
    CHECK_EQ_I(jim_curve_knob_interp(table, Q15_MIN), table[0]);
}

/* ---- the envelope ---- */

/* The classic curve of four knobs (rise, fall, level, end), as JimOS's play-style page makes it. */
static void classic(jim_voices *vs, q15 rise, q15 fall, q15 level, q15 end)
{
    jim_curve c;
    jim_curve_classic(&c, rise, fall, level, end);
    jim_voices_set_curve(vs, &c);
}

/* Ticks until the attack ends, and until decay or release fall 60 dB. */
static uint32_t attack_ticks(q15 knob)
{
    jim_voices vs;
    jim_voices_init(&vs);
    classic(&vs, knob, JIM_CURVE_INITIAL_FALL, JIM_CURVE_INITIAL_LEVEL, JIM_CURVE_INITIAL_END);
    jim_voices_note_on(&vs, 60, 127);
    uint32_t ticks = 0;
    while (vs.voice[0].amp.stage == 1 && ticks < 100000) {
        jim_voice_tick(&vs, 0);
        ticks++;
    }
    return ticks;
}

static uint32_t release_ticks(q15 knob)
{
    jim_voices vs;
    jim_voices_init(&vs);
    classic(&vs, 0, JIM_CURVE_INITIAL_FALL, Q15_MAX, knob);
    jim_voices_note_on(&vs, 60, 127);
    for (int i = 0; i < 4; i++) {
        jim_voice_tick(&vs, 0);
    }
    jim_voices_note_off(&vs, 60);
    uint32_t ticks = 0;
    while (vs.voice[0].amp.level > Q31_MAX / 1000 && ticks < 100000) {
        jim_voice_tick(&vs, 0);
        ticks++;
    }
    return ticks;
}

/* Shown times (microseconds) against the measured ones: within 2 % and a tick (726 us). */
static void test_envelope_times(void)
{
    for (int32_t knob = 0; knob <= Q15_MAX; knob += 2047) {
        const uint32_t shown_a = jim_curve_line_knob_us((q15)knob);
        const uint32_t measured_a = attack_ticks((q15)knob) * 32000u / 441u * 10u; /* ticks to us */
        CHECK(measured_a + measured_a / 50u + 726u >= shown_a && shown_a + shown_a / 50u + 726u >= measured_a);
        const uint32_t shown_r = jim_curve_fall_knob_us((q15)knob);
        const uint32_t measured_r = release_ticks((q15)knob) * 32000u / 441u * 10u;
        CHECK(measured_r + measured_r / 50u + 726u >= shown_r && shown_r + shown_r / 50u + 726u >= measured_r);
    }
    /* the ends of the ranges */
    CHECK(jim_voice_shown(JIM_VOICE_GLIDE, 0) == 0u);
    CHECK(jim_voice_shown(JIM_VOICE_GLIDE, 1) >= 5000u);
    CHECK_EQ_I(jim_voice_shown(JIM_VOICE_MODE, 10922), JIM_VOICE_MONO);
    CHECK_EQ_I(jim_voice_shown(JIM_VOICE_BEND_RANGE, jim_voice_initial[JIM_VOICE_BEND_RANGE]), 2);
    CHECK_EQ_I(jim_voice_shown(JIM_VOICE_DETUNE, jim_voice_initial[JIM_VOICE_DETUNE]), 150);
}

/* Decay settles on sustain; sustain 0 and full; a retrigger mid-release rises from where it is. */
static void test_envelope_shape(void)
{
    jim_voices vs;
    jim_voices_init(&vs);
    classic(&vs, JIM_CURVE_INITIAL_RISE, JIM_CURVE_INITIAL_FALL, 16384, JIM_CURVE_INITIAL_END);
    jim_voices_note_on(&vs, 60, 127);
    jim_voice_take(&vs, 0);
    q31 level = 0;
    for (int i = 0; i < 20000; i++) {
        level = jim_voice_tick(&vs, 0);
    }
    CHECK_EQ_I(vs.voice[0].amp.stage, 3); /* the wait */
    CHECK_EQ_I(level, q15_to_q31(16384));
    jim_voices_note_off(&vs, 60);
    for (int i = 0; i < 300; i++) {
        level = jim_voice_tick(&vs, 0);
    }
    const q31 mid = level;
    CHECK(mid > 0 && mid < q15_to_q31(16384));
    jim_voices_note_on(&vs, 60, 127); /* its own releasing voice, taken back: no jump to 0 */
    CHECK(vs.voice[0].amp.level == mid);
    CHECK_EQ_I(jim_voice_take(&vs, 0) & JIM_VOICE_STARTED, 0);
    CHECK(jim_voice_tick(&vs, 0) > mid);
}

/* ---- play modes ---- */

static unsigned sounding(const jim_voices *vs)
{
    unsigned n = 0;
    for (unsigned i = 0; i < JIM_VOICES; i++) {
        n += vs->voice[i].active;
    }
    return n;
}

static int voice_of(const jim_voices *vs, uint8_t note)
{
    for (unsigned i = 0; i < JIM_VOICES; i++) {
        if (vs->voice[i].active && vs->voice[i].held && vs->voice[i].note == note) {
            return (int)i;
        }
    }
    return -1;
}

static void test_poly(void)
{
    jim_voices vs;
    jim_voices_init(&vs);
    for (uint8_t n = 0; n < JIM_VOICES; n++) {
        CHECK_EQ_I(jim_voices_note_on(&vs, (uint8_t)(60 + n), 100), 1u << n); /* free voices in order */
        CHECK_EQ_I(jim_voice_take(&vs, n), JIM_VOICE_STARTED | JIM_VOICE_TRIGGERED);
    }
    CHECK_EQ_I(sounding(&vs), JIM_VOICES);
    /* all held: the ninth takes the oldest (60's) */
    jim_voices_note_on(&vs, 80, 100);
    CHECK_EQ_I(voice_of(&vs, 80), 0);
    CHECK_EQ_I(voice_of(&vs, 60), -1);
    /* one released: the next takes it, not the oldest held */
    jim_voices_note_off(&vs, 64);
    CHECK_EQ_I(jim_voice_take(&vs, 4), JIM_VOICE_RELEASED);
    jim_voices_note_on(&vs, 81, 100);
    CHECK_EQ_I(voice_of(&vs, 81), 4);
    /* velocity: 127 is 32766, above it clamps */
    jim_voices_note_on(&vs, 82, 255);
    CHECK_EQ_I(vs.voice[voice_of(&vs, 82)].velocity, 32766);
    /* stop: everything released, then silent */
    jim_voices_stop(&vs);
    for (unsigned i = 0; i < JIM_VOICES; i++) {
        CHECK(!vs.voice[i].held);
    }
    for (int t = 0; t < 4000; t++) {
        jim_voices_tick(&vs);
        for (unsigned i = 0; i < JIM_VOICES; i++) {
            jim_voice_tick(&vs, i);
        }
    }
    CHECK_EQ_I(sounding(&vs), 0);
}

static void set_mode(jim_voices *vs, jim_voice_mode mode)
{
    jim_voices_set(vs, JIM_VOICE_MODE, (q15)(mode * Q15_MAX / (JIM_VOICE_MODES - 1)));
    CHECK_EQ_I(vs->mode, mode);
}

static void test_mono_and_legato(void)
{
    for (int legato = 0; legato < 2; legato++) {
        jim_voices vs;
        jim_voices_init(&vs);
        set_mode(&vs, legato ? JIM_VOICE_LEGATO : JIM_VOICE_MONO);
        jim_voices_note_on(&vs, 60, 100);
        CHECK_EQ_I(jim_voice_take(&vs, 0), JIM_VOICE_STARTED | JIM_VOICE_TRIGGERED);
        jim_voices_note_on(&vs, 64, 100);
        CHECK_EQ_I(jim_voice_take(&vs, 0), legato ? 0u : JIM_VOICE_TRIGGERED);
        CHECK_EQ_I(vs.voice[0].note, 64);
        CHECK_EQ_I(sounding(&vs), 1);
        jim_voices_note_off(&vs, 60); /* not the top: nothing changes */
        CHECK_EQ_I(jim_voice_take(&vs, 0), 0);
        jim_voices_note_on(&vs, 67, 100);
        jim_voice_take(&vs, 0);
        jim_voices_note_off(&vs, 67); /* back to 64, still held */
        CHECK_EQ_I(vs.voice[0].note, 64);
        CHECK_EQ_I(vs.voice[0].increment, jim_pitch_increment(64 * 256));
        CHECK_EQ_I(jim_voice_take(&vs, 0), legato ? 0u : JIM_VOICE_TRIGGERED);
        jim_voices_note_off(&vs, 64);
        CHECK_EQ_I(jim_voice_take(&vs, 0), JIM_VOICE_RELEASED);
        CHECK_EQ_I(vs.depth, 0);
    }
}

/* More held notes than the stack: the oldest are forgotten, the newest still return. */
static void test_stack_overflow(void)
{
    jim_voices vs;
    jim_voices_init(&vs);
    set_mode(&vs, JIM_VOICE_MONO);
    for (uint8_t n = 0; n < 24; n++) {
        jim_voices_note_on(&vs, (uint8_t)(48 + n), 100);
    }
    CHECK_EQ_I(vs.depth, JIM_VOICE_STACK);
    jim_voices_note_off(&vs, 71);
    CHECK_EQ_I(vs.voice[0].note, 70);
    for (uint8_t n = 0; n < 24; n++) {
        jim_voices_note_off(&vs, (uint8_t)(48 + n));
    }
    CHECK_EQ_I(vs.depth, 0);
    CHECK(!vs.voice[0].held);
}

static void test_unison(void)
{
    jim_voices vs;
    jim_voices_init(&vs);
    set_mode(&vs, JIM_VOICE_UNISON_MODE);
    jim_voices_set(&vs, JIM_VOICE_DETUNE, Q15_MAX); /* 50 cents, full spread */
    jim_voices_note_on(&vs, 60, 100);
    CHECK_EQ_I(sounding(&vs), JIM_VOICE_UNISON);
    int32_t offsets = 0, pans = 0;
    for (unsigned i = 0; i < JIM_VOICE_UNISON; i++) {
        offsets += vs.voice[i].offset;
        pans += vs.voice[i].pan;
    }
    CHECK_EQ_I(offsets, 0);
    CHECK_EQ_I(pans, 0);
    CHECK(vs.voice[0].offset < -32000 && vs.voice[3].offset > 32000); /* about half a semitone */
    CHECK(vs.voice[0].pan < -32000 && vs.voice[3].pan > 32000);
    CHECK(vs.voice[0].increment < jim_pitch_increment(60 * 256) && vs.voice[3].increment > jim_pitch_increment(60 * 256));
    /* each at half the level a poly voice would have */
    jim_voices poly;
    jim_voices_init(&poly);
    jim_voices_note_on(&poly, 60, 100);
    CHECK_EQ_I(jim_voice_tick(&vs, 0), jim_voice_tick(&poly, 0) >> 1);
    /* back to poly: the stack let go */
    set_mode(&vs, JIM_VOICE_POLY);
    for (unsigned i = 0; i < JIM_VOICE_UNISON; i++) {
        CHECK(!vs.voice[i].held);
    }
}

/* Glide moves towards the target every tick, never past it, and lands on it; off, the pitch jumps. */
static void test_glide(void)
{
    jim_voices vs;
    jim_voices_init(&vs);
    set_mode(&vs, JIM_VOICE_MONO);
    jim_voices_set(&vs, JIM_VOICE_GLIDE, 16384); /* about 100 ms */
    jim_voices_note_on(&vs, 60, 100);
    CHECK_EQ_I(vs.voice[0].pitch, 60 << 16); /* nothing to glide from */
    jim_voices_note_on(&vs, 72, 100);
    int32_t previous = vs.voice[0].pitch;
    CHECK_EQ_I(previous, 60 << 16);
    int ticks = 0;
    while (vs.voice[0].pitch != 72 << 16 && ticks < 10000) {
        jim_voice_tick(&vs, 0);
        CHECK(vs.voice[0].pitch > previous && vs.voice[0].pitch <= 72 << 16);
        previous = vs.voice[0].pitch;
        ticks++;
    }
    /* 12 semitones down to 1/256 of one is ln(3072) = 8 time constants, less what the minimum step saves at the
     * end (about 1.3 here) */
    const uint32_t tau_ticks = jim_voice_shown(JIM_VOICE_GLIDE, 16384) * 441u / 320000u;
    CHECK(ticks > (int)(tau_ticks * 6u) && ticks < (int)(tau_ticks * 8u + 2u));
    /* poly glides from the last note played */
    set_mode(&vs, JIM_VOICE_POLY);
    jim_voices_note_on(&vs, 48, 100);
    CHECK_EQ_I(vs.voice[voice_of(&vs, 48)].pitch, 72 << 16);
    /* glide off: a jump */
    jim_voices_set(&vs, JIM_VOICE_GLIDE, 0);
    jim_voices_note_on(&vs, 50, 100);
    CHECK_EQ_I(vs.voice[voice_of(&vs, 50)].pitch, 50 << 16);
}

static void test_bend(void)
{
    jim_voices vs;
    jim_voices_init(&vs);
    jim_voices_note_on(&vs, 60, 100);
    jim_voices_bend(&vs, Q15_MAX); /* 2 semitones up, approached */
    for (int t = 0; t < 300; t++) {
        jim_voices_tick(&vs);
        jim_voice_tick(&vs, 0);
    }
    CHECK(vs.voice[0].at >= 62 * 256 - 1 && vs.voice[0].at <= 62 * 256);
    jim_voices_bend(&vs, Q15_MIN);
    for (int t = 0; t < 300; t++) {
        jim_voices_tick(&vs);
        jim_voice_tick(&vs, 0);
    }
    CHECK(vs.voice[0].at >= 58 * 256 - 1 && vs.voice[0].at <= 58 * 256);
    jim_voices_set(&vs, JIM_VOICE_BEND_RANGE, Q15_MAX); /* 24 semitones, from the next bend */
    jim_voices_bend(&vs, Q15_MAX);
    for (int t = 0; t < 300; t++) {
        jim_voices_tick(&vs);
        jim_voice_tick(&vs, 0);
    }
    CHECK(vs.voice[0].at >= 84 * 256 - 1 && vs.voice[0].at <= 84 * 256);
    jim_voices_bend(&vs, 0);
    for (int t = 0; t < 300; t++) {
        jim_voices_tick(&vs);
        jim_voice_tick(&vs, 0);
    }
    CHECK_EQ_I(vs.voice[0].at, 60 * 256);
    CHECK_EQ_I(vs.voice[0].increment, jim_note_to_increment(60));
}

/* Bad settings are refused or clamped, never out of range. */
static void test_edges(void)
{
    jim_voices vs;
    jim_voices_init(&vs);
    CHECK_EQ_I(jim_voices_set(&vs, JIM_VOICE_SETTINGS, 1000), 0);
    const jim_curve_play was = vs.curve;
    jim_curve bad;
    jim_curve_classic(&bad, 0, 0, 0, 0);
    bad.held = 9;
    jim_voices_set_curve(&vs, &bad); /* a curve that isn't valid is not taken */
    CHECK_EQ_I(vs.curve.held, was.held);
    CHECK_EQ_I(vs.curve.rate[1], was.rate[1]);
    jim_voices_set(&vs, JIM_VOICE_OWN_2, 1234); /* the play-style module's own: nothing is played by it */
    CHECK_EQ_I(vs.curve.target[2], was.target[2]);
    jim_voices_set(&vs, JIM_VOICE_MODE, -1);
    CHECK_EQ_I(vs.mode, JIM_VOICE_POLY);
    jim_voices_set(&vs, JIM_VOICE_MODE, Q15_MAX);
    CHECK_EQ_I(vs.mode, JIM_VOICE_UNISON_MODE);
    jim_voices_note_on(&vs, 200, 0); /* note 200 is 72; velocity 0 is silent but plays */
    CHECK_EQ_I(vs.voice[0].note, 72);
    jim_voices_note_off(&vs, 99); /* never played */
    CHECK(vs.voice[0].held);
    for (unsigned s = 0; s < JIM_VOICE_SETTINGS; s++) {
        CHECK(jim_voice_initial[s] >= 0);
    }
}

int main(void)
{
    test_print("test_voice\n");
    RUN(test_pitch_exact);
#ifdef JIM_TEST_HOST
    RUN(test_pitch_reference);
#endif
    RUN(test_interp_exact);
    RUN(test_envelope_times);
    RUN(test_envelope_shape);
    RUN(test_poly);
    RUN(test_mono_and_legato);
    RUN(test_stack_overflow);
    RUN(test_unison);
    RUN(test_glide);
    RUN(test_bend);
    RUN(test_edges);
    return test_summary();
}
