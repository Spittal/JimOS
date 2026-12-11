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

/* The classic curve of four knobs (rise, fall, level, end), as JimOS's expression page makes it. */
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

/* ---- E293: the settings since ---- */

static q15 choice_of(unsigned i, unsigned n)
{
    return (q15)(i * Q15_MAX / (n - 1u));
}

static void tick_all(jim_voices *vs)
{
    jim_voices_tick(vs);
    for (unsigned i = 0; i < JIM_VOICES; i++) {
        if (vs->voice[i].active) {
            jim_voice_tick(vs, i);
        }
    }
}

/* The defaults are what the voices did before the settings were there: following them changes nothing, a note has
 * its own velocity, its equal-tempered pitch, the curve as written. */
static void test_defaults(void)
{
    jim_voices vs;
    jim_voices_init(&vs);
    CHECK_EQ_I(jim_voices_follow(&vs, jim_voice_initial, JIM_VOICE_SETTINGS), 0);
    CHECK_EQ_I(vs.priority, JIM_VOICE_LAST);
    CHECK_EQ_I(vs.glide_legato, 0);
    CHECK_EQ_I(vs.glide_rate, 0);
    CHECK_EQ_I(vs.shaped, 0);
    CHECK_EQ_I(vs.tuned, 0);
    CHECK_EQ_I(vs.count, JIM_VOICES);
    for (unsigned n = 0; n < 128; n += 7) {
        jim_voices_note_on(&vs, (uint8_t)n, (uint8_t)(n ? n : 1));
        const jim_voice *v = &vs.voice[voice_of(&vs, (uint8_t)n)];
        CHECK_EQ_I(v->velocity, (n ? n : 1) * 258);
        CHECK_EQ_I(v->pitch, (int32_t)n << 16);
        CHECK_EQ_I(v->increment, jim_pitch_increment((int32_t)n * 256));
        CHECK_EQ_I(v->amp.speed, JIM_CURVE_SPEED_ONE);
        CHECK_EQ_I(v->amp.stage, 1);
    }
}

/* Mono's note priority: the lowest (or highest) held note sounds; a note that isn't it is held unheard, and heard
 * when the one above it goes. */
static void test_priority(void)
{
    jim_voices vs;
    jim_voices_init(&vs);
    set_mode(&vs, JIM_VOICE_MONO);
    jim_voices_set(&vs, JIM_VOICE_PRIORITY, choice_of(JIM_VOICE_LOWEST, JIM_VOICE_PRIORITIES));
    CHECK_EQ_I(vs.priority, JIM_VOICE_LOWEST);
    jim_voices_note_on(&vs, 60, 100);
    CHECK_EQ_I(jim_voice_take(&vs, 0), JIM_VOICE_STARTED | JIM_VOICE_TRIGGERED);
    jim_voices_note_on(&vs, 64, 90); /* higher: held, unheard */
    CHECK_EQ_I(vs.voice[0].note, 60);
    CHECK_EQ_I(jim_voice_take(&vs, 0), 0);
    CHECK_EQ_I(vs.voice[0].velocity, 100 * 258);
    jim_voices_note_on(&vs, 55, 80); /* lower: it sounds */
    CHECK_EQ_I(vs.voice[0].note, 55);
    CHECK_EQ_I(jim_voice_take(&vs, 0), JIM_VOICE_TRIGGERED);
    jim_voices_note_off(&vs, 64); /* an unheard one: nothing */
    CHECK_EQ_I(jim_voice_take(&vs, 0), 0);
    jim_voices_note_on(&vs, 64, 90);
    jim_voices_note_off(&vs, 55); /* back to the lowest still held */
    CHECK_EQ_I(vs.voice[0].note, 60);
    jim_voices_note_off(&vs, 60);
    CHECK_EQ_I(vs.voice[0].note, 64);
    CHECK(vs.voice[0].held);
    jim_voices_note_off(&vs, 64);
    CHECK(!vs.voice[0].held);
    CHECK_EQ_I(vs.depth, 0);

    jim_voices_set(&vs, JIM_VOICE_PRIORITY, choice_of(JIM_VOICE_HIGHEST, JIM_VOICE_PRIORITIES));
    CHECK_EQ_I(vs.priority, JIM_VOICE_HIGHEST);
    jim_voices_note_on(&vs, 60, 100);
    jim_voices_note_on(&vs, 55, 100);
    CHECK_EQ_I(vs.voice[0].note, 60);
    jim_voices_note_on(&vs, 67, 100);
    CHECK_EQ_I(vs.voice[0].note, 67);
    jim_voices_note_off(&vs, 67);
    CHECK_EQ_I(vs.voice[0].note, 60);
    jim_voices_note_off(&vs, 60);
    CHECK_EQ_I(vs.voice[0].note, 55);
    /* unison goes by it too */
    jim_voices_note_off(&vs, 55);
    set_mode(&vs, JIM_VOICE_UNISON_MODE);
    jim_voices_note_on(&vs, 60, 100);
    jim_voices_note_on(&vs, 50, 100);
    for (unsigned i = 0; i < JIM_VOICE_UNISON; i++) {
        CHECK_EQ_I(vs.voice[i].note, 60);
    }
}

/* Glide only for a note played while another is held; and at a constant rate (an octave in the setting's time)
 * instead of in a fixed time. */
static void test_glide_options(void)
{
    jim_voices vs;
    jim_voices_init(&vs);
    set_mode(&vs, JIM_VOICE_MONO);
    jim_voices_set(&vs, JIM_VOICE_GLIDE, 16384);
    jim_voices_set(&vs, JIM_VOICE_GLIDE_WHEN, Q15_MAX);
    CHECK_EQ_I(vs.glide_legato, 1);
    jim_voices_note_on(&vs, 60, 100);
    jim_voices_note_off(&vs, 60);
    jim_voices_note_on(&vs, 72, 100); /* nothing held: a jump */
    CHECK_EQ_I(vs.voice[0].pitch, 72 << 16);
    jim_voices_note_on(&vs, 60, 100); /* 72 held: it glides */
    CHECK_EQ_I(vs.voice[0].pitch, 72 << 16);
    CHECK_EQ_I(vs.voice[0].target, 60 << 16);
    jim_voices_note_off(&vs, 60);
    jim_voices_note_off(&vs, 72);
    set_mode(&vs, JIM_VOICE_POLY);
    jim_voices_note_on(&vs, 48, 100); /* poly: nothing held, a jump */
    CHECK_EQ_I(vs.voice[voice_of(&vs, 48)].pitch, 48 << 16);
    jim_voices_note_on(&vs, 50, 100); /* one held: from the last note */
    CHECK_EQ_I(vs.voice[voice_of(&vs, 50)].pitch, 48 << 16);

    /* constant rate: the same step every tick, an octave in the shown time, two octaves in twice that */
    int32_t octave_ticks = 0;
    for (int octaves = 1; octaves <= 2; octaves++) {
        jim_voices_init(&vs);
        set_mode(&vs, JIM_VOICE_MONO);
        jim_voices_set(&vs, JIM_VOICE_GLIDE, 16384);
        jim_voices_set(&vs, JIM_VOICE_GLIDE_KIND, Q15_MAX);
        CHECK_EQ_I(vs.glide_rate, 1);
        jim_voices_note_on(&vs, 48, 100);
        jim_voices_note_on(&vs, (uint8_t)(48 + 12 * octaves), 100);
        const int32_t target = (48 + 12 * octaves) << 16;
        int32_t ticks = 0, previous = vs.voice[0].pitch;
        CHECK_EQ_I(previous, 48 << 16);
        while (vs.voice[0].pitch != target && ticks < 100000) {
            jim_voice_tick(&vs, 0);
            const int32_t step = vs.voice[0].pitch - previous;
            CHECK(step == vs.glide || vs.voice[0].pitch == target);
            CHECK(step > 0 && step <= vs.glide);
            previous = vs.voice[0].pitch;
            ticks++;
        }
        if (octaves == 1) {
            octave_ticks = ticks;
            const int32_t shown = (int32_t)(jim_voice_shown(JIM_VOICE_GLIDE, 16384) * 441u / 320000u);
            CHECK(ticks >= shown - shown / 50 - 1 && ticks <= shown + shown / 50 + 1);
        } else {
            CHECK(ticks >= 2 * octave_ticks - 2 && ticks <= 2 * octave_ticks + 2);
        }
    }
    /* by time, two octaves take about what one does (the share of the distance a tick): not twice */
    int32_t timed[2];
    for (int octaves = 1; octaves <= 2; octaves++) {
        jim_voices_init(&vs);
        set_mode(&vs, JIM_VOICE_MONO);
        jim_voices_set(&vs, JIM_VOICE_GLIDE, 16384);
        jim_voices_note_on(&vs, 48, 100);
        jim_voices_note_on(&vs, (uint8_t)(48 + 12 * octaves), 100);
        int32_t ticks = 0;
        while (vs.voice[0].pitch != (48 + 12 * octaves) << 16 && ticks < 100000) {
            jim_voice_tick(&vs, 0);
            ticks++;
        }
        timed[octaves - 1] = ticks;
    }
    CHECK(timed[1] > timed[0] && timed[1] < timed[0] * 3 / 2);
}

/* Ticks until the first segment of the curve ends. */
static int32_t rise_ticks(jim_voices *vs, uint8_t note, uint8_t velocity)
{
    jim_voices_stop(vs);
    for (int t = 0; t < 20000; t++) {
        tick_all(vs);
    }
    jim_voices_note_on(vs, note, velocity);
    const jim_voice *v = &vs->voice[voice_of(vs, note)];
    int32_t ticks = 0;
    while (v->amp.stage % JIM_CURVE_STAGES == 1u && ticks < 100000) {
        tick_all(vs);
        ticks++;
    }
    return ticks;
}

/* Velocity: how much of a note's level it shapes (all of it by default, none at 0), and whether it paces the
 * curve (not by default). */
static void test_velocity(void)
{
    jim_voices vs;
    jim_voices_init(&vs);
    jim_voices_set(&vs, JIM_VOICE_VELOCITY, 0); /* off: every note at full level */
    CHECK_EQ_I(vs.shaped, 1);
    const uint8_t struck[] = { 1, 64, 100, 127 };
    for (unsigned i = 0; i < 4; i++) {
        jim_voices_note_on(&vs, (uint8_t)(60 + i), struck[i]);
        CHECK_EQ_I(vs.voice[voice_of(&vs, (uint8_t)(60 + i))].velocity, 127 * 258);
    }
    jim_voices_set(&vs, JIM_VOICE_VELOCITY, Q15_MAX); /* all: the note's own, exactly */
    CHECK_EQ_I(vs.shaped, 0);
    for (unsigned i = 0; i < 4; i++) {
        jim_voices_note_on(&vs, (uint8_t)(70 + i), struck[i]);
        CHECK_EQ_I(vs.voice[voice_of(&vs, (uint8_t)(70 + i))].velocity, struck[i] * 258);
    }
    int32_t before = 127 * 258;
    for (int amount = 0; amount <= Q15_MAX; amount += 1489) { /* between: from full down to its own, never past */
        jim_voices_set(&vs, JIM_VOICE_VELOCITY, (q15)amount);
        jim_voices_note_on(&vs, 80, 64);
        const int32_t level = vs.voice[voice_of(&vs, 80)].velocity;
        CHECK(level <= before && level >= 64 * 258);
        before = level;
        jim_voices_note_off(&vs, 80);
    }
    jim_voices_set(&vs, JIM_VOICE_VELOCITY, 16384); /* half: halfway */
    jim_voices_note_on(&vs, 81, 1);
    CHECK(vs.voice[voice_of(&vs, 81)].velocity > 16400 && vs.voice[voice_of(&vs, 81)].velocity < 16640);

    /* the curve's times: at the setting's top a soft note is two octaves slower, at its bottom faster; a note at
     * 127 always plays the curve as written */
    jim_voices_init(&vs);
    classic(&vs, 16384, JIM_CURVE_INITIAL_FALL, JIM_CURVE_INITIAL_LEVEL, 0); /* an attack of about 100 ms */
    const int32_t written = rise_ticks(&vs, 60, 1);
    CHECK(written > 100);
    CHECK_EQ_I(rise_ticks(&vs, 60, 127), written); /* at the default velocity doesn't pace it */
    jim_voices_set(&vs, JIM_VOICE_VELOCITY_TIME, Q15_MAX);
    CHECK_EQ_I(vs.shaped, 1);
    CHECK_EQ_I(rise_ticks(&vs, 60, 127), written);
    CHECK_EQ_I(vs.voice[voice_of(&vs, 60)].amp.speed, JIM_CURVE_SPEED_ONE);
    const int32_t soft = rise_ticks(&vs, 60, 1);
    CHECK(soft >= written * 4 - 4 && soft <= written * 4 + 4);
    const int32_t middle = rise_ticks(&vs, 60, 64);
    CHECK(middle > written * 3 / 2 && middle < written * 5 / 2); /* an octave slower */
    jim_voices_set(&vs, JIM_VOICE_VELOCITY_TIME, 0);
    const int32_t fast = rise_ticks(&vs, 60, 1);
    CHECK(fast >= written / 4 - 1 && fast <= written / 4 + 1);
    jim_voices_set(&vs, JIM_VOICE_VELOCITY_TIME, JIM_VOICE_CENTRE);
    CHECK_EQ_I(vs.shaped, 0);
    CHECK_EQ_I(rise_ticks(&vs, 60, 1), written);
}

/* Key tracking: the level and the curve's times by the note, around middle C; none by default. */
static void test_key_tracking(void)
{
    jim_voices vs;
    jim_voices_init(&vs);
    jim_voices_set(&vs, JIM_VOICE_KEY_LEVEL, Q15_MAX); /* 6 dB an octave up */
    CHECK_EQ_I(vs.shaped, 1);
    jim_voices_note_on(&vs, 60, 50);
    CHECK_EQ_I(vs.voice[voice_of(&vs, 60)].velocity, 50 * 258);
    jim_voices_note_on(&vs, 72, 50);
    CHECK(vs.voice[voice_of(&vs, 72)].velocity >= 100 * 258 - 8 && vs.voice[voice_of(&vs, 72)].velocity <= 100 * 258 + 8);
    jim_voices_note_on(&vs, 48, 50);
    CHECK(vs.voice[voice_of(&vs, 48)].velocity >= 25 * 258 - 8 && vs.voice[voice_of(&vs, 48)].velocity <= 25 * 258 + 8);
    jim_voices_note_on(&vs, 96, 100); /* never past full */
    CHECK_EQ_I(vs.voice[voice_of(&vs, 96)].velocity, 127 * 258);
    jim_voices_set(&vs, JIM_VOICE_KEY_LEVEL, 0); /* 6 dB an octave down */
    jim_voices_note_on(&vs, 84, 100);
    CHECK(vs.voice[voice_of(&vs, 84)].velocity >= 25 * 258 - 8 && vs.voice[voice_of(&vs, 84)].velocity <= 25 * 258 + 8);
    int32_t before = 0;
    jim_voices_stop(&vs);
    for (uint8_t n = 24; n <= 60; n += 3) { /* and rising with every note below */
        jim_voices_note_on(&vs, n, 5);
        const int32_t level = vs.voice[voice_of(&vs, n)].velocity;
        CHECK(n == 24 || level < before);
        before = level;
        jim_voices_note_off(&vs, n);
    }

    jim_voices_init(&vs);
    classic(&vs, 16384, JIM_CURVE_INITIAL_FALL, JIM_CURVE_INITIAL_LEVEL, 0);
    const int32_t written = rise_ticks(&vs, 60, 100);
    jim_voices_set(&vs, JIM_VOICE_KEY_TIME, Q15_MAX); /* an octave up: twice as fast */
    CHECK_EQ_I(rise_ticks(&vs, 60, 100), written);
    const int32_t up = rise_ticks(&vs, 72, 100), down = rise_ticks(&vs, 48, 100);
    CHECK(up >= written / 2 - 1 && up <= written / 2 + 1);
    CHECK(down >= written * 2 - 2 && down <= written * 2 + 2);
    jim_voices_set(&vs, JIM_VOICE_KEY_TIME, 0); /* the other way */
    const int32_t slower = rise_ticks(&vs, 72, 100);
    CHECK(slower >= written * 2 - 2 && slower <= written * 2 + 2);
    /* a voice at another speed that has come to the wait is at the plain stage (it costs the plain tick), keeps its
     * level there, and its release is paced again: half the time an octave up */
    int32_t fall[2] = { 0, 0 };
    for (int k = 0; k < 2; k++) {
        const uint8_t note = k ? 72 : 60;
        jim_voices_set(&vs, JIM_VOICE_KEY_TIME, Q15_MAX);
        classic(&vs, 0, 0, Q15_MAX, 16384);
        jim_voices_stop(&vs);
        for (int t = 0; t < 20000; t++) {
            tick_all(&vs);
        }
        jim_voices_note_on(&vs, note, 100);
        const jim_voice *v = &vs.voice[voice_of(&vs, note)];
        for (int t = 0; t < 200; t++) {
            tick_all(&vs);
        }
        CHECK_EQ_I(v->amp.stage, 3);
        CHECK(v->amp.level >= Q31_MAX - 65536);
        CHECK_EQ_I(v->amp.speed != JIM_CURVE_SPEED_ONE, k);
        jim_voices_note_off(&vs, note);
        CHECK_EQ_I(v->amp.stage, k ? 4 + JIM_CURVE_STAGES : 4);
        while (v->amp.level > Q31_MAX / 1000 && fall[k] < 100000) {
            tick_all(&vs);
            fall[k]++;
        }
    }
    CHECK(fall[0] > 50 && fall[1] >= fall[0] / 2 - 1 && fall[1] <= fall[0] / 2 + 1);
    /* a released voice at another speed still ends: silent, and its stage 0 */
    jim_voices_stop(&vs);
    for (int t = 0; t < 40000; t++) {
        tick_all(&vs);
    }
    CHECK_EQ_I(sounding(&vs), 0);
}

/* The voice count: how many poly uses (and unison stacks, up to its four); fewer lets the others go. */
/* E349: a voice stolen from a note still sounding is the new note's at once, but fades over one tick before its
 * envelope starts (cut at once, it popped); a key up or a stop meanwhile are kept. */
static void test_steal_fades(void)
{
    jim_voices vs;
    jim_voices_init(&vs);
    jim_voices_set(&vs, JIM_VOICE_COUNT, 0); /* one voice */
    jim_voices_note_on(&vs, 60, 100);
    jim_voice_take(&vs, 0);
    q31 level = 0;
    for (int t = 0; t < 200; t++) {
        jim_voices_tick(&vs);
        level = jim_voice_tick(&vs, 0);
    }
    CHECK(level > 0);
    /* stolen: the new note's at once, no start yet */
    CHECK_EQ_I(jim_voices_note_on(&vs, 64, 90), 0u);
    CHECK_EQ_I(vs.voice[0].note, 64);
    CHECK_EQ_I(vs.voice[0].held, 1);
    CHECK_EQ_I(vs.voice[0].increment, jim_note_to_increment(64));
    CHECK_EQ_I(vs.voice[0].stealing, 1);
    /* the next tick: silent (the engine ramps to 0 across it), nothing started */
    CHECK_EQ_I(jim_voices_tick(&vs), 0u);
    CHECK_EQ_I(jim_voice_tick(&vs, 0), 0);
    CHECK_EQ_I(vs.voice[0].active, 1);
    /* the one after: started and triggered, as an event's news */
    CHECK_EQ_I(jim_voices_tick(&vs), 1u);
    CHECK_EQ_I(jim_voice_take(&vs, 0), JIM_VOICE_STARTED | JIM_VOICE_TRIGGERED);
    CHECK_EQ_I(vs.voice[0].stealing, 0);
    level = jim_voice_tick(&vs, 0);
    for (int t = 0; t < 200; t++) {
        jim_voices_tick(&vs);
        level = jim_voice_tick(&vs, 0);
    }
    CHECK(level > 0);
    /* a key up while it fades: it starts, then releases at once */
    jim_voices_note_on(&vs, 67, 100);
    jim_voices_note_off(&vs, 67);
    jim_voices_tick(&vs);
    jim_voice_tick(&vs, 0);
    CHECK_EQ_I(jim_voices_tick(&vs), 1u);
    CHECK_EQ_I(jim_voice_take(&vs, 0) & (JIM_VOICE_STARTED | JIM_VOICE_RELEASED),
               JIM_VOICE_STARTED | JIM_VOICE_RELEASED);
    CHECK_EQ_I(vs.voice[0].held, 0);
    /* a stop while it fades: nothing starts, silent */
    for (int t = 0; t < 20000; t++) {
        tick_all(&vs);
    }
    jim_voices_note_on(&vs, 60, 100);
    for (int t = 0; t < 200; t++) {
        tick_all(&vs);
    }
    jim_voices_note_on(&vs, 62, 100);
    CHECK_EQ_I(vs.voice[0].stealing, 1);
    jim_voices_stop(&vs);
    CHECK_EQ_I(vs.voice[0].stealing, 0);
    CHECK_EQ_I(jim_voices_tick(&vs), 0u);
    CHECK_EQ_I(jim_voice_tick(&vs, 0), 0);
    CHECK_EQ_I(vs.voice[0].active, 0);
    /* a voice that has fallen silent isn't stolen: it starts at once */
    jim_voice_take(&vs, 0); /* the stop's release */
    jim_voices_note_on(&vs, 65, 100);
    CHECK_EQ_I(vs.voice[0].stealing, 0);
    CHECK_EQ_I(jim_voice_take(&vs, 0), JIM_VOICE_STARTED | JIM_VOICE_TRIGGERED);
}

static void test_voice_count(void)
{
    jim_voices vs;
    jim_voices_init(&vs);
    for (unsigned count = 1; count <= JIM_VOICES; count++) {
        jim_voices_set(&vs, JIM_VOICE_COUNT, choice_of(count - 1u, JIM_VOICES));
        CHECK_EQ_I(vs.count, count);
    }
    for (uint8_t n = 0; n < JIM_VOICES; n++) {
        jim_voices_note_on(&vs, (uint8_t)(60 + n), 100);
    }
    CHECK_EQ_I(sounding(&vs), JIM_VOICES);
    jim_voices_set(&vs, JIM_VOICE_COUNT, choice_of(3, JIM_VOICES)); /* four: the other four released */
    for (unsigned i = 0; i < JIM_VOICES; i++) {
        CHECK_EQ_I(vs.voice[i].held, i < 4u);
    }
    jim_voices_stop(&vs);
    for (int t = 0; t < 20000; t++) {
        tick_all(&vs);
    }
    for (uint8_t n = 0; n < 6; n++) { /* six notes on four voices: the oldest two stolen */
        jim_voices_note_on(&vs, (uint8_t)(60 + n), 100);
    }
    CHECK_EQ_I(sounding(&vs), 4);
    CHECK_EQ_I(voice_of(&vs, 60), -1);
    CHECK_EQ_I(voice_of(&vs, 61), -1);
    CHECK_EQ_I(voice_of(&vs, 64), 0);
    CHECK_EQ_I(voice_of(&vs, 65), 1);
    jim_voices_set(&vs, JIM_VOICE_COUNT, 0); /* one: poly on a single voice */
    jim_voices_note_on(&vs, 70, 100);
    jim_voices_note_on(&vs, 71, 100);
    CHECK_EQ_I(voice_of(&vs, 71), 0);
    CHECK_EQ_I(voice_of(&vs, 70), -1);
    /* unison: as many as the count allows, up to four, spread evenly */
    for (unsigned count = 1; count <= JIM_VOICES; count++) {
        jim_voices_init(&vs);
        jim_voices_set(&vs, JIM_VOICE_COUNT, choice_of(count - 1u, JIM_VOICES));
        set_mode(&vs, JIM_VOICE_UNISON_MODE);
        jim_voices_set(&vs, JIM_VOICE_DETUNE, Q15_MAX);
        jim_voices_note_on(&vs, 60, 100);
        const unsigned stack = count < JIM_VOICE_UNISON ? count : JIM_VOICE_UNISON;
        CHECK_EQ_I(sounding(&vs), stack);
        int32_t offsets = 0, pans = 0;
        for (unsigned i = 0; i < stack; i++) {
            offsets += vs.voice[i].offset;
            pans += vs.voice[i].pan;
            CHECK(i == 0 || vs.voice[i].offset > vs.voice[i - 1].offset);
        }
        CHECK_EQ_I(offsets, 0);
        CHECK_EQ_I(pans, 0);
        if (stack == 1) { /* one voice: a mono voice, at its whole level */
            CHECK_EQ_I(vs.voice[0].unison, 0);
        } else {
            CHECK(vs.voice[0].offset < -32000 && vs.voice[stack - 1].offset > 32000);
        }
    }
}

/* A tuning's steps for a note: tenths of a cent to the nearest 1/256 semitone, halves away from zero. */
static int32_t tuning_steps(int32_t tenths)
{
    const int32_t steps = ((tenths < 0 ? -tenths : tenths) * 256 + 500) / 1000;
    return tenths < 0 ? -steps : steps;
}

/* The tuning: an offset for each of the twelve notes and a reference, added to a note's pitch when it starts. */
static void test_tuning(void)
{
    jim_voices vs;
    jim_voices_init(&vs);
    static jim_tuning t; /* the voices keep the pointer */
    t = (jim_tuning){ { 0 }, 0, 0 };
    jim_voices_set_tuning(&vs, &t);
    CHECK_EQ_I(vs.tuned, 0); /* equal temperament: the pitch path is the default's */
    jim_voices_note_on(&vs, 69, 100);
    CHECK_EQ_I(vs.voice[voice_of(&vs, 69)].pitch, 69 << 16);
    jim_voices_stop(&vs);

    t.reference = -318; /* A = 432 Hz */
    jim_voices_set_tuning(&vs, &t);
    CHECK_EQ_I(vs.tuned, 1);
    jim_voices_note_on(&vs, 69, 100);
    CHECK_EQ_I(vs.voice[voice_of(&vs, 69)].pitch, (69 << 16) - 81 * 256);
    CHECK_EQ_I(vs.voice[voice_of(&vs, 69)].increment, jim_pitch_increment(69 * 256 - 81));
    {
        /* 432 Hz within a 1/256-semitone step (0.1 Hz): the increment against 440's */
        const uint32_t a440 = jim_pitch_increment(69 * 256), a = vs.voice[voice_of(&vs, 69)].increment;
        const uint32_t hz_x100 = (uint32_t)(((uint64_t)a * 44000u + a440 / 2u) / a440);
        CHECK(hz_x100 >= 43190u && hz_x100 <= 43210u);
    }
    jim_voices_stop(&vs);

    /* every note of 0..127 takes its own class's offset (and the reference) */
    for (int i = 0; i < 12; i++) {
        t.offset[i] = (int16_t)((i - 6) * 37 + 5);
    }
    t.reference = 79;
    jim_voices_set_tuning(&vs, &t);
    for (unsigned n = 0; n < 128; n++) {
        jim_voices_note_on(&vs, (uint8_t)n, 100);
        CHECK_EQ_I(vs.voice[voice_of(&vs, (uint8_t)n)].pitch,
                   ((int32_t)n << 16) + tuning_steps(t.offset[n % 12] + 79) * 256);
        jim_voices_note_off(&vs, (uint8_t)n);
    }
    /* the limits, both ways: an octave */
    for (int i = 0; i < 12; i++) {
        t.offset[i] = i & 1 ? JIM_TUNING_MAX : -JIM_TUNING_MAX;
    }
    t.reference = 0;
    CHECK(jim_tuning_ok(&t));
    jim_voices_set_tuning(&vs, &t);
    jim_voices_note_on(&vs, 60, 100);
    CHECK_EQ_I(vs.voice[voice_of(&vs, 60)].pitch, 48 << 16);
    jim_voices_note_on(&vs, 61, 100);
    CHECK_EQ_I(vs.voice[voice_of(&vs, 61)].pitch, 73 << 16);
    jim_voices_stop(&vs);
    /* one out of range, or with its padding set, isn't taken: the tuning before stays */
    static jim_tuning bad;
    bad = t;
    bad.offset[5] = JIM_TUNING_MAX + 1;
    CHECK(!jim_tuning_ok(&bad));
    jim_voices_set_tuning(&vs, &bad);
    CHECK(vs.tuning == &t);
    bad = t;
    bad.zero = 1;
    CHECK(!jim_tuning_ok(&bad));
    bad = t;
    bad.reference = -JIM_TUNING_MAX - 1;
    CHECK(!jim_tuning_ok(&bad));
    /* none: equal temperament */
    jim_voices_set_tuning(&vs, 0);
    CHECK_EQ_I(vs.tuned, 0);
    jim_voices_note_on(&vs, 61, 100);
    CHECK_EQ_I(vs.voice[voice_of(&vs, 61)].pitch, 61 << 16);
    /* mono glides to the tuned pitch; a tuning set while a note sounds is for the next note */
    jim_voices_init(&vs);
    t = (jim_tuning){ { 0 }, 500, 0 };
    jim_voices_note_on(&vs, 60, 100);
    jim_voices_set_tuning(&vs, &t);
    jim_voice_tick(&vs, 0);
    CHECK_EQ_I(vs.voice[0].pitch, 60 << 16);
    jim_voices_note_on(&vs, 62, 100);
    CHECK_EQ_I(vs.voice[1].pitch, (62 << 16) + 128 * 256);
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
    jim_voices_set(&vs, JIM_VOICE_OWN_2, 1234); /* the expression module's own: nothing is played by it */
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

/* ---- per-note expression (E314) ---- */

/* An engine that plays expression: its voices and their block in one state, as jim_voices_expressive wants. */
typedef struct expressive {
    jim_voices vs;
    jim_voices_expression x;
} expressive;

static void expressive_init(expressive *e)
{
    jim_voices_init(&e->vs);
    jim_voices_expressive(&e->vs, &e->x);
}

/* The definitions, written out again in 64 bits. A note's bend: the value's share of the range, in 1/256 semitone,
 * rounded down. */
static int32_t reference_note_bend(int32_t value, int32_t semitones)
{
    const int64_t p = value < -Q15_MAX ? -Q15_MAX : value;
    const int64_t scaled = p * semitones * 256;
    return (int32_t)(scaled >= 0 ? scaled / 32768 : -((-scaled + 32767) / 32768));
}

/* The touch a pressure asks for: a quarter of the level at none, 3/4 more over the 7 bits kept. */
static int32_t reference_touch(int32_t value)
{
    const int64_t seven = value < 0 ? 0 : value / 256;
    return (int32_t)(8192 + seven * 258 * 3 / 4);
}

static int32_t reference_velocity(int32_t struck, int32_t touch)
{
    return (int32_t)(((int64_t)struck * 258 * (touch + 1)) / 32768);
}

static q15 range_of(int semitones)
{
    return (q15)((semitones * Q15_MAX + 95) / 96); /* the setting that rounds to it */
}

/* Ids: the same number twice is two notes, each with its voice, its note off and its expression. */
static void test_express_ids(void)
{
    static expressive e;
    expressive_init(&e);
    jim_voices *vs = &e.vs;
    jim_voices_note_on_id(vs, 60, 100, 1);
    jim_voices_note_on_id(vs, 60, 90, 2);
    jim_voices_note_on(vs, 60, 80); /* and a plain one */
    CHECK_EQ_I(sounding(vs), 3);
    CHECK_EQ_I(vs->voice[0].id, 1);
    CHECK_EQ_I(vs->voice[1].id, 2);
    CHECK_EQ_I(vs->voice[2].id, 0);
    CHECK_EQ_I(vs->id, 0); /* left as it was for the next plain note */
    jim_voices_express(vs, 2, 0, JIM_VOICE_EXPRESS_BEND | JIM_VOICE_EXPRESS_START, 8192);
    CHECK_EQ_I(vs->expressed, 2);
    CHECK_EQ_I(e.x.note[1].bend, reference_note_bend(8192, 48));
    CHECK_EQ_I(e.x.note[1].bend, 12 * 256);
    CHECK_EQ_I(vs->voice[1].offset, 12 << 16);
    CHECK_EQ_I(vs->voice[1].velocity, 90 * 258); /* bent, never pressed: its level is its own */
    CHECK_EQ_I(vs->moving, 0);
    CHECK_EQ_I(vs->voice[0].offset, 0);
    CHECK_EQ_I(vs->voice[2].offset, 0);
    CHECK_EQ_I(vs->voice[1].increment, jim_note_to_increment(72));
    CHECK_EQ_I(vs->voice[0].increment, jim_note_to_increment(60));
    jim_voices_note_off_id(vs, 60, 1);
    CHECK_EQ_I(vs->voice[0].held, 0);
    CHECK_EQ_I(vs->voice[1].held, 1);
    CHECK_EQ_I(vs->voice[2].held, 1);
    jim_voices_note_off(vs, 60); /* the plain one's */
    CHECK_EQ_I(vs->voice[1].held, 1);
    CHECK_EQ_I(vs->voice[2].held, 0);
    jim_voices_note_off_id(vs, 60, 3); /* nobody's */
    CHECK_EQ_I(vs->voice[1].held, 1);
    jim_voices_note_on_id(vs, 60, 100, 1); /* its own released voice again, not the bent one's */
    CHECK_EQ_I(vs->voice[0].held, 1);
    CHECK_EQ_I(vs->voice[0].id, 1);
    /* with id 0: the note of that number, every voice sounding it; JIM_NOTE_ANY: every note */
    jim_voices_express(vs, 0, 60, JIM_VOICE_EXPRESS_TIMBRE, 100 * 256);
    CHECK_EQ_I(e.x.note[0].timbre, 100);
    CHECK_EQ_I(e.x.note[1].timbre, 100);
    CHECK_EQ_I(e.x.note[2].timbre, 100); /* releasing, still sounding */
    CHECK_EQ_I(e.x.note[3].timbre, 64);
    jim_voices_note_on(vs, 67, 100);
    jim_voices_express(vs, 0, JIM_NOTE_ANY, JIM_VOICE_EXPRESS_TIMBRE, 0);
    CHECK_EQ_I(e.x.note[0].timbre, 0);
    CHECK_EQ_I(e.x.note[3].timbre, 0);
    jim_voices_express(vs, 0, 61, JIM_VOICE_EXPRESS_TIMBRE, Q15_MAX); /* no such note */
    jim_voices_express(vs, 9, 60, JIM_VOICE_EXPRESS_TIMBRE, Q15_MAX); /* no such id */
    jim_voices_express(vs, 0, JIM_NOTE_ANY, JIM_VOICE_EXPRESSIONS, Q15_MAX); /* no such kind */
    CHECK_EQ_I(e.x.note[0].timbre, 0);

    /* an engine without the block: an id is a plain note, expression nothing */
    static jim_voices plain;
    jim_voices_init(&plain);
    jim_voices_note_on_id(&plain, 60, 100, 1);
    jim_voices_note_on_id(&plain, 62, 100, 2);
    CHECK_EQ_I(plain.voice[0].id, 0);
    CHECK_EQ_I(plain.voice[1].id, 0);
    jim_voices_express(&plain, 1, 0, JIM_VOICE_EXPRESS_BEND | JIM_VOICE_EXPRESS_START, 8192);
    jim_voices_express(&plain, 0, JIM_NOTE_ANY, JIM_VOICE_EXPRESS_PRESSURE, 0);
    CHECK_EQ_I(plain.expressed, 0);
    CHECK_EQ_I(plain.voice[0].offset, 0);
    CHECK_EQ_I(plain.voice[0].velocity, 100 * 258);
    jim_voices_note_off_id(&plain, 60, 7); /* any id: the note of that number */
    CHECK_EQ_I(plain.voice[0].held, 0);
    tick_all(&plain);
    CHECK_EQ_I(plain.voice[1].increment, jim_note_to_increment(62));
}

/* A note's bend: the definition at every range and across the values; with the note's start it lands, otherwise it
 * is approached without overshoot and arrives; the channel's bend adds to it. */
static void test_express_bend(void)
{
    static const int ranges[] = { 0, 1, 2, 12, 24, 48, 95, 96 };
    static expressive e;
    for (unsigned r = 0; r < sizeof ranges / sizeof ranges[0]; r++) {
        expressive_init(&e);
        jim_voices *vs = &e.vs;
        jim_voices_set(vs, JIM_VOICE_NOTE_BEND_RANGE, range_of(ranges[r]));
        CHECK_EQ_I(jim_voice_shown(JIM_VOICE_NOTE_BEND_RANGE, range_of(ranges[r])), ranges[r]);
        jim_voices_note_on_id(vs, 60, 100, 5);
        for (int32_t value = -32768; value <= 32767; value += 97) {
            jim_voices_express(vs, 5, 0, JIM_VOICE_EXPRESS_BEND | JIM_VOICE_EXPRESS_START, (q15)value);
            const int32_t want = reference_note_bend(value, ranges[r]);
            CHECK_EQ_I(e.x.note[0].bend, want);
            CHECK_EQ_I(e.x.note[0].bend_to, want);
            CHECK_EQ_I(vs->voice[0].offset, want * 256);
            CHECK_EQ_I(vs->voice[0].increment, jim_pitch_increment(60 * 256 + want));
            CHECK_EQ_I(vs->moving, 0);
        }
    }
    CHECK_EQ_I(reference_note_bend(Q15_MAX, 96), 96 * 256 - 1); /* a hair under the whole range, as the channel's */
    CHECK_EQ_I(reference_note_bend(-32768, 48), reference_note_bend(-Q15_MAX, 48));

    expressive_init(&e);
    jim_voices *vs = &e.vs;
    jim_voices_note_on_id(vs, 60, 100, 1);
    jim_voices_note_on_id(vs, 60, 100, 2);
    jim_voices_express(vs, 1, 0, JIM_VOICE_EXPRESS_BEND, 16384); /* after the start: on its way */
    jim_voices_express(vs, 2, 0, JIM_VOICE_EXPRESS_BEND, -16384);
    const int32_t up = reference_note_bend(16384, 48);
    CHECK_EQ_I(up, 24 * 256);
    CHECK_EQ_I(e.x.note[0].bend, 0);
    CHECK_EQ_I(e.x.note[0].bend_to, up);
    CHECK_EQ_I(vs->moving, 3);
    int32_t last = 0;
    int ticks = 0;
    while (vs->moving && ticks < 1000) {
        tick_all(vs);
        ticks++;
        CHECK(e.x.note[0].bend > last && e.x.note[0].bend <= up); /* towards it, never past */
        CHECK(e.x.note[1].bend < 0 && e.x.note[1].bend >= reference_note_bend(-16384, 48));
        CHECK_EQ_I(vs->voice[0].offset, e.x.note[0].bend * 256);
        CHECK_EQ_I(vs->voice[0].increment, jim_pitch_increment(60 * 256 + e.x.note[0].bend));
        CHECK_EQ_I(vs->voice[1].increment, jim_pitch_increment(60 * 256 + e.x.note[1].bend));
        last = e.x.note[0].bend;
    }
    CHECK(ticks > 20 && ticks < 200); /* 1/16 of the distance a tick: tens of milliseconds, not a jump */
    CHECK_EQ_I(e.x.note[0].bend, up);
    CHECK_EQ_I(e.x.note[1].bend, reference_note_bend(-16384, 48));
    CHECK_EQ_I(vs->voice[0].increment, jim_note_to_increment(84));
    CHECK_EQ_I(vs->voice[1].increment, jim_note_to_increment(36));
    /* the channel's bend on top: both notes, by its own range (2 semitones) */
    jim_voices_bend(vs, Q15_MAX);
    for (int t = 0; t < 400; t++) {
        tick_all(vs);
    }
    CHECK_EQ_I(vs->voice[0].increment, jim_pitch_increment(84 * 256 + (vs->bend >> 8)));
    CHECK(vs->bend > (2 << 16) - 64 && vs->bend <= 2 << 16);
    CHECK_EQ_I(vs->voice[0].offset, up * 256);
    /* a change of the range leaves a bend where it is until its next value */
    jim_voices_set(vs, JIM_VOICE_NOTE_BEND_RANGE, range_of(2));
    tick_all(vs);
    CHECK_EQ_I(e.x.note[0].bend, up);
    jim_voices_express(vs, 1, 0, JIM_VOICE_EXPRESS_BEND | JIM_VOICE_EXPRESS_START, 16384);
    CHECK_EQ_I(e.x.note[0].bend, 256);
}

/* Pressure: kept as 7 bits; with the setting at level it is the note's level through `velocity`, a quarter at none
 * to all of it; off, the level is the note's own. */
static void test_express_pressure(void)
{
    static expressive e;
    expressive_init(&e);
    jim_voices *vs = &e.vs;
    CHECK_EQ_I(jim_voice_shown(JIM_VOICE_PRESSURE, jim_voice_initial[JIM_VOICE_PRESSURE]), JIM_VOICE_PRESSURE_LEVEL);
    CHECK_EQ_I(jim_voice_shown(JIM_VOICE_NOTE_BEND_RANGE, jim_voice_initial[JIM_VOICE_NOTE_BEND_RANGE]), 48);
    jim_voices_note_on_id(vs, 60, 100, 1);
    jim_voices_note_on_id(vs, 64, 50, 2);
    CHECK_EQ_I(vs->voice[0].velocity, 100 * 258);
    CHECK_EQ_I(e.x.note[0].touch, Q15_MAX);
    for (int32_t value = -300; value <= 32767; value += 131) {
        jim_voices_express(vs, 1, 0, JIM_VOICE_EXPRESS_PRESSURE | JIM_VOICE_EXPRESS_START, (q15)value);
        CHECK_EQ_I(e.x.note[0].pressure, value < 0 ? 0 : value / 256);
        CHECK_EQ_I(e.x.note[0].touch, reference_touch(value));
        CHECK_EQ_I(vs->voice[0].velocity, reference_velocity(100, reference_touch(value)));
        CHECK_EQ_I(vs->voice[1].velocity, 50 * 258); /* the other note: its own */
    }
    CHECK_EQ_I(reference_touch(0), JIM_VOICE_TOUCH_FLOOR);
    CHECK(reference_touch(Q15_MAX) > 32700 && reference_touch(Q15_MAX) <= Q15_MAX);
    CHECK(vs->voice[0].velocity > 100 * 258 - 64); /* full pressure: the note's whole level, about */
    /* after the start: approached, level falling steadily to the quarter */
    jim_voices_express(vs, 1, 0, JIM_VOICE_EXPRESS_PRESSURE, 0);
    CHECK_EQ_I(vs->moving, 1);
    int32_t last = vs->voice[0].velocity;
    int ticks = 0;
    while (vs->moving && ticks < 1000) {
        tick_all(vs);
        ticks++;
        CHECK(vs->voice[0].velocity <= last);
        CHECK_EQ_I(vs->voice[0].velocity, reference_velocity(100, e.x.note[0].touch));
        last = vs->voice[0].velocity;
    }
    CHECK(ticks > 20 && ticks < 200);
    CHECK_EQ_I(e.x.note[0].touch, JIM_VOICE_TOUCH_FLOOR);
    CHECK_EQ_I(vs->voice[0].velocity, reference_velocity(100, 8192));
    CHECK(vs->voice[0].velocity >= 100 * 258 / 4 && vs->voice[0].velocity <= 100 * 258 / 4 + 4); /* 12 dB down */
    /* the setting off: the level goes back to the note's own, exactly, and pressure is still there to read */
    jim_voices_set(vs, JIM_VOICE_PRESSURE, 0);
    jim_voices_express(vs, 1, 0, JIM_VOICE_EXPRESS_PRESSURE, 77 * 256);
    for (int t = 0; t < 400; t++) {
        tick_all(vs);
    }
    CHECK_EQ_I(vs->moving, 0);
    CHECK_EQ_I(e.x.note[0].touch, Q15_MAX);
    CHECK_EQ_I(vs->voice[0].velocity, 100 * 258);
    CHECK_EQ_I(e.x.note[0].pressure, 77);
    /* velocity and key tracking off their defaults: the touch is on the level they make */
    expressive_init(&e);
    jim_voices_set(vs, JIM_VOICE_VELOCITY, 16384);
    jim_voices_set(vs, JIM_VOICE_KEY_LEVEL, Q15_MAX);
    jim_voices_note_on_id(vs, 72, 40, 1);
    const int32_t own = vs->voice[0].velocity;
    jim_voices_express(vs, 1, 0, JIM_VOICE_EXPRESS_PRESSURE | JIM_VOICE_EXPRESS_START, 64 * 256);
    CHECK_EQ_I(vs->voice[0].velocity, (int32_t)(((int64_t)own * (reference_touch(64 * 256) + 1)) / 32768));
}

/* Mono, legato and unison: the note that sounds has every voice, and its expression with them; another note's
 * expression isn't the new note's, in any mode. */
static void test_express_modes(void)
{
    static expressive e;
    jim_voices *vs = &e.vs;
    /* unison: a note's bend to all its voices, the detune between them kept */
    expressive_init(&e);
    set_mode(vs, JIM_VOICE_UNISON_MODE);
    jim_voices_set(vs, JIM_VOICE_DETUNE, Q15_MAX);
    jim_voices_note_on_id(vs, 60, 100, 4);
    int32_t before[JIM_VOICE_UNISON];
    for (unsigned i = 0; i < JIM_VOICE_UNISON; i++) {
        before[i] = vs->voice[i].offset;
    }
    jim_voices_express(vs, 4, 0, JIM_VOICE_EXPRESS_BEND | JIM_VOICE_EXPRESS_START, 8192);
    jim_voices_express(vs, 4, 0, JIM_VOICE_EXPRESS_PRESSURE | JIM_VOICE_EXPRESS_START, 0);
    for (unsigned i = 0; i < JIM_VOICE_UNISON; i++) {
        CHECK_EQ_I(vs->voice[i].offset, before[i] + (12 << 16));
        CHECK_EQ_I(vs->voice[i].velocity, reference_velocity(100, 8192));
    }
    jim_voices_set(vs, JIM_VOICE_DETUNE, 0); /* the detune changed under a bent note: the bend stays */
    for (unsigned i = 0; i < JIM_VOICE_UNISON; i++) {
        CHECK_EQ_I(vs->voice[i].offset, 12 << 16);
    }
    /* a second held note (lower priority: last) takes the voices: none of the first one's expression */
    jim_voices_note_on_id(vs, 64, 90, 5);
    for (unsigned i = 0; i < JIM_VOICE_UNISON; i++) {
        CHECK_EQ_I(vs->voice[i].id, 5);
        CHECK_EQ_I(vs->voice[i].offset, 0);
        CHECK_EQ_I(vs->voice[i].velocity, 90 * 258);
    }
    jim_voices_express(vs, 4, 0, JIM_VOICE_EXPRESS_BEND | JIM_VOICE_EXPRESS_START, -8192); /* held, not sounding */
    CHECK_EQ_I(vs->voice[0].offset, 0);
    tick_all(vs);
    CHECK_EQ_I(vs->expressed, 0);
    CHECK_EQ_I(e.x.note[0].bend, 0);
    CHECK_EQ_I(e.x.note[0].touch, Q15_MAX);
    jim_voices_note_off_id(vs, 64, 5); /* back to the first, by its id: it sounds again, unexpressed until it moves */
    CHECK_EQ_I(vs->voice[0].id, 4);
    CHECK_EQ_I(vs->voice[0].note, 60);
    CHECK_EQ_I(vs->voice[0].held, 1);
    jim_voices_note_off_id(vs, 60, 4);
    CHECK_EQ_I(vs->voice[0].held, 0);

    /* mono: two notes of one number are two held notes */
    expressive_init(&e);
    set_mode(vs, JIM_VOICE_MONO);
    jim_voices_note_on_id(vs, 60, 100, 1);
    jim_voices_note_on_id(vs, 60, 100, 2);
    CHECK_EQ_I(vs->depth, 2);
    CHECK_EQ_I(vs->voice[0].id, 2);
    jim_voices_express(vs, 2, 0, JIM_VOICE_EXPRESS_BEND | JIM_VOICE_EXPRESS_START, 8192);
    CHECK_EQ_I(vs->voice[0].offset, 12 << 16);
    jim_voices_note_off_id(vs, 60, 2);
    CHECK_EQ_I(vs->depth, 1);
    CHECK_EQ_I(vs->voice[0].id, 1);
    CHECK_EQ_I(vs->voice[0].held, 1);
    CHECK_EQ_I(vs->voice[0].offset, 0); /* the other note of that number: not bent */
    CHECK_EQ_I(vs->voice[0].increment, jim_note_to_increment(60));
    jim_voices_note_off_id(vs, 60, 1);
    CHECK_EQ_I(vs->depth, 0);
    CHECK_EQ_I(vs->voice[0].held, 0);

    /* poly: a voice stolen from an expressed note starts clean, at once and with its own start values */
    expressive_init(&e);
    for (uint8_t n = 0; n < JIM_VOICES; n++) {
        jim_voices_note_on_id(vs, (uint8_t)(40 + n), 100, (uint8_t)(n + 1));
    }
    jim_voices_express(vs, 0, JIM_NOTE_ANY, JIM_VOICE_EXPRESS_BEND, 20000); /* all on their way */
    jim_voices_express(vs, 0, JIM_NOTE_ANY, JIM_VOICE_EXPRESS_PRESSURE, 0);
    tick_all(vs);
    tick_all(vs);
    CHECK(e.x.note[0].bend > 0 && e.x.note[0].touch < Q15_MAX);
    CHECK_EQ_I(vs->moving, 0xFF);
    jim_voices_note_on_id(vs, 70, 80, 9); /* steals voice 0 */
    CHECK_EQ_I(vs->voice[0].note, 70);
    CHECK_EQ_I(vs->voice[0].offset, 0);
    CHECK_EQ_I(vs->voice[0].velocity, 80 * 258);
    CHECK_EQ_I(vs->voice[0].increment, jim_note_to_increment(70));
    tick_all(vs);
    CHECK_EQ_I(vs->expressed, 0xFE);
    CHECK_EQ_I(vs->moving, 0xFE);
    CHECK_EQ_I(e.x.note[0].bend, 0);
    CHECK_EQ_I(e.x.note[0].bend_to, 0);
    CHECK_EQ_I(e.x.note[0].touch, Q15_MAX);
    CHECK_EQ_I(e.x.note[0].pressure, 0);
    CHECK_EQ_I(e.x.note[0].timbre, 64);
    CHECK_EQ_I(vs->voice[0].offset, 0);
    CHECK_EQ_I(vs->voice[0].velocity, 80 * 258);
    jim_voices_note_on_id(vs, 71, 80, 10); /* steals voice 1; its start values before any tick */
    jim_voices_express(vs, 10, 0, JIM_VOICE_EXPRESS_PRESSURE | JIM_VOICE_EXPRESS_START, 127 * 256);
    CHECK_EQ_I(e.x.note[1].bend, 0); /* nothing of the stolen note's bend */
    CHECK_EQ_I(e.x.note[1].bend_to, 0);
    CHECK_EQ_I(vs->voice[1].offset, 0);
    CHECK_EQ_I(vs->voice[1].velocity, reference_velocity(80, reference_touch(127 * 256)));
    tick_all(vs);
    CHECK_EQ_I(vs->voice[1].increment, jim_note_to_increment(71));
    CHECK_EQ_I(vs->expressed, 0xFE);
    jim_voices_stop(vs);
    for (int t = 0; t < 20000; t++) {
        tick_all(vs);
    }
    CHECK_EQ_I(sounding(vs), 0);
    jim_voices_note_on(vs, 60, 100); /* a plain note after it all: plain */
    tick_all(vs);
    CHECK_EQ_I(vs->voice[0].offset, 0);
    CHECK_EQ_I(vs->voice[0].velocity, 100 * 258);
}

/* With no ids and no expression, an engine that plays expression and one that doesn't are the same voices: every
 * field of every voice, through notes, modes, bends and ticks. */
static void test_express_plain_is_plain(void)
{
    static expressive e;
    static jim_voices plain;
    expressive_init(&e);
    jim_voices_init(&plain);
    uint32_t seed = 12345u;
    for (int step = 0; step < 6000; step++) {
        seed = seed * 1664525u + 1013904223u;
        const uint32_t r = seed >> 8;
        const uint8_t note = (uint8_t)(48 + (r >> 4) % 24u);
        switch (r % 16u) {
        case 0: case 1: case 2: case 3:
            jim_voices_note_on_id(&e.vs, note, (uint8_t)(1 + (r >> 12) % 127u), 0);
            jim_voices_note_on(&plain, note, (uint8_t)(1 + (r >> 12) % 127u));
            break;
        case 4: case 5: case 6:
            jim_voices_note_off_id(&e.vs, note, 0);
            jim_voices_note_off(&plain, note);
            break;
        case 7:
            jim_voices_set(&e.vs, JIM_VOICE_MODE, choice_of((r >> 12) % 4u, 4));
            jim_voices_set(&plain, JIM_VOICE_MODE, choice_of((r >> 12) % 4u, 4));
            break;
        case 8:
            jim_voices_bend(&e.vs, (q15)((int32_t)((r >> 4) & 0xFFFFu) - 32768));
            jim_voices_bend(&plain, (q15)((int32_t)((r >> 4) & 0xFFFFu) - 32768));
            break;
        case 9:
            jim_voices_set(&e.vs, JIM_VOICE_GLIDE, (q15)((r >> 4) & 0x7FFFu));
            jim_voices_set(&plain, JIM_VOICE_GLIDE, (q15)((r >> 4) & 0x7FFFu));
            break;
        default:
            tick_all(&e.vs);
            tick_all(&plain);
            break;
        }
        for (unsigned i = 0; i < JIM_VOICES; i++) {
            const jim_voice *a = &e.vs.voice[i], *b = &plain.voice[i];
            CHECK_EQ_I(a->increment, b->increment);
            CHECK_EQ_I(a->pitch, b->pitch);
            CHECK_EQ_I(a->offset, b->offset);
            CHECK_EQ_I(a->velocity, b->velocity);
            CHECK_EQ_I(a->amp.level, b->amp.level);
            CHECK_EQ_I(a->note, b->note);
            CHECK_EQ_I(a->held, b->held);
            CHECK_EQ_I(a->active, b->active);
            CHECK_EQ_I(a->news, b->news);
            CHECK_EQ_I(a->pan, b->pan);
            CHECK_EQ_I(a->id, 0);
        }
        CHECK_EQ_I(e.vs.expressed, 0);
        CHECK_EQ_I(e.vs.depth, plain.depth);
    }
}

/* ---- the bend glide (E352) ---- */

/* At its default the bend is what it always was: the channel's 1/16 of the distance a tick, landing within 16; a
 * note's own 1/16 too, one unit a tick within 16. Both written out again here, checked every tick over random bends. */
static void test_bend_glide_default(void)
{
    expressive e;
    expressive_init(&e);
    jim_voices *vs = &e.vs;
    CHECK_EQ_I(JIM_VOICE_SET(vs, JIM_VOICE_BEND_GLIDE), JIM_VOICE_INITIAL_BEND_GLIDE);
    CHECK_EQ_I(vs->bend_glide, 1 << 27);
    jim_voices_note_on_id(vs, 60, 100, 1);
    int32_t bend = 0, note = 0, note_to = 0;
    uint32_t r = 12345u;
    for (int t = 0; t < 4000; t++) {
        if (t % 37 == 0) {
            r = r * 1664525u + 1013904223u;
            const q15 to = (q15)((int32_t)((r >> 8) & 0xFFFFu) - 32768);
            jim_voices_bend(vs, to);
            jim_voices_express(vs, 1, 60, JIM_VOICE_EXPRESS_BEND, (q15)-to);
            const int32_t p = -to < -Q15_MAX ? -Q15_MAX : -to;
            note_to = (p * 48) >> 7;
        }
        const int32_t d = vs->bend_target - bend;
        bend = d > -16 && d < 16 ? vs->bend_target : bend + (d >> 4);
        const int32_t n = note_to - note;
        note += n >= 16 || n <= -16 ? n >> 4 : n > 0 ? 1 : n < 0 ? -1 : 0;
        jim_voices_tick(vs);
        CHECK_EQ_I(vs->bend, bend);
        CHECK_EQ_I(e.x.note[0].bend, note);
    }
}

/* Ticks until a bend of two semitones is 1 - 1/e of the way (a time constant), from a bend glide of `value`. */
static int32_t ticks_to_constant(jim_voices *vs, q15 value)
{
    jim_voices_set(vs, JIM_VOICE_BEND_GLIDE, value);
    jim_voices_bend(vs, 0);
    vs->bend = 0;
    jim_voices_bend(vs, Q15_MAX);
    const int32_t goal = ((vs->bend_target >> 8) * 41427) >> 8; /* 1 - 1/e = 0.63212 */
    int32_t t = 0;
    while (vs->bend < goal && t < 200000) {
        jim_voices_tick(vs);
        t++;
    }
    return t;
}

/* Free: each time on the knob takes that long (a time constant, within 2 % or a tick), 0 is at once; synced: the
 * division at the tempo given, 120 BPM without one; the words a page shows. */
static void test_bend_glide_times(void)
{
    jim_voices vs;
    jim_voices_init(&vs);
    jim_voices_note_on(&vs, 60, 100);
    static const int grid[] = { 1, 10, 25, 50, 75, 100 };
    for (unsigned i = 0; i < sizeof grid / sizeof grid[0]; i++) {
        const q15 v = JIM_VOICE_BEND_FREE(grid[i]);
        const uint32_t us = jim_voice_shown(JIM_VOICE_BEND_GLIDE, v);
        const int32_t want = (int32_t)(((us + 50u) / 100u * 11025u + 40000u) / 80000u); /* 1378.125 ticks a second */
        const int32_t got = ticks_to_constant(&vs, v);
        const int32_t slack = want / 50 > 1 ? want / 50 : 1;
        if (!(got >= want - slack && got <= want + slack)) {
            test_print("  free ");
            test_print_int(grid[i]);
            test_print(": ");
            test_print_int(got);
            test_print(" ticks, want ");
            test_print_int(want);
            test_print("\n");
        }
        CHECK(got >= want - slack && got <= want + slack);
    }
    CHECK_EQ_I(jim_voice_shown(JIM_VOICE_BEND_GLIDE, JIM_VOICE_BEND_FREE(0)), 0);
    const uint32_t longest = jim_voice_shown(JIM_VOICE_BEND_GLIDE, JIM_VOICE_BEND_FREE(100));
    CHECK(longest > 1980000u && longest <= 2000000u); /* 2 s, the knob's last step a hair short of it */
    CHECK_EQ_I(jim_voice_shown(JIM_VOICE_BEND_GLIDE, JIM_VOICE_INITIAL_BEND_GLIDE), 11243u);
    CHECK_EQ_I(ticks_to_constant(&vs, JIM_VOICE_INITIAL_BEND_GLIDE), 16); /* 1/16 a tick: 15.5 ticks */
    CHECK_EQ_I(ticks_to_constant(&vs, 0), 1); /* at once */
    CHECK_EQ_I(vs.bend, vs.bend_target);
    /* synced: 120 BPM with no tempo; 1/16 is 125 ms, 172.3 ticks; a bar 2 s */
    static const uint32_t division_us[JIM_VOICE_BEND_DIVISIONS] = { 62500, 125000, 250000, 500000, 1000000,
                                                                    2000000 };
    for (unsigned d = 0; d < JIM_VOICE_BEND_DIVISIONS; d++) {
        const q15 v = JIM_VOICE_BEND_SYNCED(d);
        CHECK_EQ_I(jim_voice_shown(JIM_VOICE_BEND_GLIDE, v), JIM_VOICE_SHOWN_SYNCED | d);
        const int32_t want = (int32_t)((division_us[d] / 100u * 11025u + 40000u) / 80000u);
        const int32_t got = ticks_to_constant(&vs, v);
        CHECK(got >= want - want / 100 - 1 && got <= want + want / 100 + 1);
    }
    /* 60 BPM, three beats a bar: twice as long, and a bar three beats; followed as the expression's row is (the
     * settings, then the tempo) */
    q15 row[JIM_VOICE_SETTINGS];
    for (unsigned i = 0; i < JIM_VOICE_SETTINGS; i++) {
        row[i] = jim_voice_initial[i];
    }
    row[JIM_VOICE_BEND_GLIDE] = JIM_VOICE_BEND_SYNCED(1);
    (void)jim_voices_tempo_follow(&vs, jim_voices_follow(&vs, row, JIM_VOICE_SETTINGS), 2u * 15052800u, 3u);
    const q31 slow = vs.bend_glide;
    jim_voices_bend(&vs, 0);
    vs.bend = 0;
    jim_voices_bend(&vs, Q15_MAX);
    int32_t sixteenth = 0;
    while (vs.bend < (((vs.bend_target >> 8) * 41427) >> 8)) {
        jim_voices_tick(&vs);
        sixteenth++;
    }
    CHECK(sixteenth >= 341 && sixteenth <= 348); /* 250 ms: 344.5 ticks */
    CHECK_EQ_I(vs.bend_glide, slow);
    row[JIM_VOICE_BEND_GLIDE] = JIM_VOICE_BEND_SYNCED(5);
    jim_voices_tempo_follow(&vs, jim_voices_follow(&vs, row, JIM_VOICE_SETTINGS), 2u * 15052800u, 3u);
    CHECK(vs.bend_glide >= 518850 && vs.bend_glide <= 519870); /* 3 s, 4134.4 ticks: 1 - e^(-1/4134.4) of 2^31 is 519359; within 0.1 % */
    /* a tempo's change while synced takes effect at once; free, it changes nothing */
    jim_voices_tempo(&vs, 15052800u, 4u);
    CHECK(ticks_to_constant(&vs, JIM_VOICE_BEND_SYNCED(5)) <= 2756 + 28);
    jim_voices_set(&vs, JIM_VOICE_BEND_GLIDE, JIM_VOICE_BEND_FREE(50));
    const q31 free = vs.bend_glide;
    jim_voices_tempo(&vs, 4u * 15052800u, 7u);
    CHECK_EQ_I(vs.bend_glide, free);
    CHECK_EQ_I(jim_voices_tempo_follow(&vs, 5u, 4u * 15052800u, 7u), 5); /* its news passed on */
    CHECK_EQ_I(vs.bend_glide, free);
}

/* A note's own bend follows the bend glide too: at once, and slower at a longer time. */
static void test_bend_glide_note(void)
{
    expressive e;
    expressive_init(&e);
    jim_voices_set(&e.vs, JIM_VOICE_BEND_GLIDE, 0);
    jim_voices_note_on_id(&e.vs, 60, 100, 1);
    jim_voices_express(&e.vs, 1, 60, JIM_VOICE_EXPRESS_BEND, 8192);
    jim_voices_tick(&e.vs);
    CHECK_EQ_I(e.x.note[0].bend, e.x.note[0].bend_to);
    CHECK_EQ_I(e.vs.voice[0].offset, e.x.note[0].bend * 256);
    jim_voices_set(&e.vs, JIM_VOICE_BEND_GLIDE, JIM_VOICE_BEND_FREE(60)); /* about 95 ms: 131 ticks */
    jim_voices_express(&e.vs, 1, 60, JIM_VOICE_EXPRESS_BEND, 0);
    const int32_t from = e.x.note[0].bend;
    for (int t = 0; t < 40; t++) {
        jim_voices_tick(&e.vs);
    }
    CHECK(e.x.note[0].bend > 0 && e.x.note[0].bend < from); /* on its way, not there */
    for (int t = 0; t < 5000; t++) {
        jim_voices_tick(&e.vs);
    }
    CHECK_EQ_I(e.x.note[0].bend, 0);
    CHECK_EQ_I(e.vs.voice[0].offset, 0);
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
    RUN(test_defaults);
    RUN(test_priority);
    RUN(test_glide_options);
    RUN(test_velocity);
    RUN(test_key_tracking);
    RUN(test_steal_fades);
    RUN(test_voice_count);
    RUN(test_tuning);
    RUN(test_bend);
    RUN(test_edges);
    RUN(test_express_ids);
    RUN(test_express_bend);
    RUN(test_express_pressure);
    RUN(test_express_modes);
    RUN(test_express_plain_is_plain);
    RUN(test_bend_glide_default);
    RUN(test_bend_glide_times);
    RUN(test_bend_glide_note);
    return test_summary();
}
