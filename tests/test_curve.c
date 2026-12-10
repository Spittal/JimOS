/*
 * The envelope as a curve (jim/dsp/curve.h, E292): every segment kind against a 64-bit reference, the classic curve
 * tick for tick against the four-stage envelope it replaces (jim/dsp/env.h), the limits (jim_curve_ok), a release from
 * any level, a retrigger, the loop, a curve changed under a sounding voice, a voice at another speed, and a hash of a
 * general curve that must be the same on every target.
 */
#include "jim/dsp/curve.h"
#include "jim/dsp/env.h"
#include "support/reference.h"
#include "support/test.h"

/* ---- the reference: one tick of a segment, in 64 bits ---- */

typedef struct ref_at {
    int64_t level;
    uint32_t count;
    int done;
} ref_at;

/* q31_mul_q31 as tests/test_fixed.c proves it against 64 bits (the differences here are within -2^31..2^31). */
static int64_t ref_mul(int64_t a, int64_t b)
{
    return reference_mul_q31((q31)a, (q31)b);
}

static void ref_tick(ref_at *r, const jim_curve_segment *s)
{
    const int64_t t = s->target;
    r->done = 0;
    switch (s->kind) {
    case JIM_CURVE_LINE:
        if (r->level < t) {
            r->level += s->rate;
            r->level = r->level > Q31_MAX ? Q31_MAX : r->level;
            r->done = r->level >= t;
        } else {
            r->level -= s->rate;
            r->done = r->level <= t;
        }
        break;
    case JIM_CURVE_FALL: {
        const int64_t d = ref_mul(r->level - t, s->rate);
        r->level = t + d;
        r->done = d < JIM_CURVE_FLOOR;
        break;
    }
    case JIM_CURVE_EASE: {
        const int64_t d = r->level - t, left = ref_mul(d < 0 ? -d : d, s->rate);
        r->level = d < 0 ? t - left : t + left;
        r->done = left < JIM_CURVE_FLOOR;
        break;
    }
    default: /* HOLD */
        r->done = ++r->count >= (uint32_t)s->rate;
        return;
    }
    if (r->done) {
        r->level = t;
    }
}

static jim_curve_segment seg(int kind, q31 target, q31 rate)
{
    return (jim_curve_segment){ target, rate, (uint8_t)kind, { 0, 0, 0 } };
}

/* A curve of one held segment (then the wait) and a fast fall. */
static jim_curve one(jim_curve_segment s)
{
    jim_curve c = { .held = 1, .released = 1 };
    c.segment[0] = s;
    c.segment[1] = seg(JIM_CURVE_FALL, 0, 0);
    return c;
}

/* Every kind from many levels to many targets at many rates: each tick's level and the tick the segment ends on are
 * the reference's. */
static void test_kinds_against_reference(void)
{
    uint32_t seed = 0x2921u;
    for (int n = 0; n < 6000; n++) {
        const int kind = 1 + (int)(lcg(&seed) % 3u); /* LINE, FALL, EASE */
        q31 target = (q31)(lcg(&seed) & 0x7FFFFFFFu), start = (q31)(lcg(&seed) & 0x7FFFFFFFu);
        if (n % 7 == 0) {
            target = n % 14 ? 0 : Q31_MAX;
        }
        if (n % 11 == 0) {
            start = n % 22 ? target : Q31_MAX;
        }
        q31 rate;
        if (kind == JIM_CURVE_LINE) {
            rate = (q31)(JIM_CURVE_STEP_MIN + lcg(&seed) % 40000000u);
            rate = n % 5 == 0 ? Q31_MAX : rate;
        } else {
            rate = (q31)(lcg(&seed) % ((uint32_t)JIM_CURVE_FACTOR_MAX + 1u));
            rate = n % 5 == 0 ? JIM_CURVE_FACTOR_MAX - (q31)(lcg(&seed) % 4000000u) : rate;
        }
        const jim_curve c = one(seg(kind, target, rate));
        if (!jim_curve_ok(&c)) {
            CHECK(0);
            return;
        }
        jim_curve_play p = { 0 };
        jim_curve_play_set(&p, &c);
        jim_curve_at e = { 0 };
        jim_curve_gate_on(&e, JIM_CURVE_SPEED_ONE);
        e.level = start;
        ref_at r = { start, 0, 0 };
        for (int tick = 0; tick < 400 && !r.done; tick++) {
            ref_tick(&r, &c.segment[0]);
            const q31 got = jim_curve_tick(&e, &p);
            if (got != (q31)r.level || (e.stage == 2) != r.done || got < 0) {
                CHECK_EQ_I(got, r.level);
                CHECK_EQ_I(e.stage == 2, r.done);
                return;
            }
        }
        if (r.done) { /* the wait: at the target, tick after tick */
            CHECK_EQ_I(jim_curve_tick(&e, &p), target);
            CHECK_EQ_I(jim_curve_tick(&e, &p), target);
            CHECK_EQ_I(e.stage, 2);
        }
    }
}

/* A HOLD stays where it is for exactly its ticks; a LINE at Q31_MAX arrives in one. */
static void test_hold_and_instant(void)
{
    jim_curve c = { .held = 3, .released = 1 };
    c.segment[0] = seg(JIM_CURVE_LINE, Q31_MAX / 2, Q31_MAX);
    c.segment[1] = seg(JIM_CURVE_HOLD, 0, 5);
    c.segment[2] = seg(JIM_CURVE_LINE, Q31_MAX / 4, Q31_MAX / 8 + 2);
    c.segment[3] = seg(JIM_CURVE_LINE, 0, Q31_MAX / 16 + 1);
    CHECK(jim_curve_ok(&c));
    jim_curve_play p = { 0 };
    jim_curve_play_set(&p, &c);
    jim_curve_at e = { 0 };
    jim_curve_gate_on(&e, JIM_CURVE_SPEED_ONE);
    CHECK_EQ_I(jim_curve_tick(&e, &p), Q31_MAX / 2);
    for (int i = 0; i < 5; i++) {
        CHECK_EQ_I(e.stage, 2);
        CHECK_EQ_I(jim_curve_tick(&e, &p), Q31_MAX / 2);
    }
    CHECK_EQ_I(e.stage, 3);
    CHECK_EQ_I(jim_curve_tick(&e, &p), Q31_MAX / 2 - (Q31_MAX / 8 + 2)); /* a line down */
    CHECK_EQ_I(jim_curve_tick(&e, &p), Q31_MAX / 4);
    CHECK_EQ_I(e.stage, 4); /* the wait */
    CHECK_EQ_I(jim_curve_tick(&e, &p), Q31_MAX / 4);
    jim_curve_gate_off(&e, &p);
    q31 last = Q31_MAX / 4;
    int ticks = 0;
    while (!jim_curve_silent(&e) && ticks < 100) {
        const q31 level = jim_curve_tick(&e, &p);
        CHECK(level <= last && last - level <= Q31_MAX / 16 + 1);
        last = level;
        ticks++;
    }
    CHECK_EQ_I(ticks, 4);
    CHECK_EQ_I(last, 0);
    CHECK_EQ_I(jim_curve_tick(&e, &p), 0); /* silent stays silent */
    jim_curve_gate_off(&e, &p);
    CHECK(jim_curve_silent(&e));
}

/* ---- the classic curve is the four-stage envelope, tick for tick ---- */

static void classic_shape(jim_adsr_shape *s, const q15 k[4])
{
    s->attack_step = jim_curve_line_step_knob(k[0]);
    s->decay_coef = jim_curve_fall_factor_knob(k[1]);
    s->sustain = q15_to_q31(k[2]);
    s->release_coef = jim_curve_fall_factor_knob(k[3]);
}

/* Gates opened, closed and opened again at random moments, the four knobs changed under the note at random (the
 * sustain level raised and lowered in mid-decay among them): the curve's level and whether the voice still sounds
 * are jim_adsr_tick's at every tick. */
static void test_classic_is_the_four_stage_envelope(void)
{
    uint32_t seed = 0x1973u;
    uint32_t hash = TEST_HASH_START;
    for (int n = 0; n < 400; n++) {
        q15 k[4];
        for (int i = 0; i < 4; i++) {
            k[i] = (q15)(lcg(&seed) % 32768u);
        }
        if (n % 3 == 0) { /* short times, so every stage is passed through */
            k[0] = (q15)(lcg(&seed) % 9000u);
            k[1] = (q15)(lcg(&seed) % 9000u);
            k[3] = (q15)(lcg(&seed) % 9000u);
        }
        if (n % 17 == 0) {
            k[2] = n % 34 ? 0 : Q15_MAX;
        }
        jim_adsr_shape shape;
        classic_shape(&shape, k);
        jim_curve c;
        jim_curve_classic(&c, k[0], k[1], k[2], k[3]);
        CHECK(jim_curve_ok(&c));
        jim_curve_play p = { 0 };
        jim_curve_play_set(&p, &c);
        jim_adsr a = { 0, JIM_ADSR_IDLE };
        jim_curve_at e = { 0 };
        for (int tick = 0; tick < 1500; tick++) {
            const uint32_t r = lcg(&seed) % 400u;
            if (r == 0 || tick == 0) {
                jim_adsr_gate_on(&a);
                jim_curve_gate_on(&e, JIM_CURVE_SPEED_ONE);
            } else if (r == 1 || r == 2) {
                jim_adsr_gate_off(&a);
                jim_curve_gate_off(&e, &p);
            } else if (r < 7) { /* a knob turned under the note */
                k[r - 3u] = (q15)(lcg(&seed) % 32768u);
                classic_shape(&shape, k);
                jim_curve_classic(&c, k[0], k[1], k[2], k[3]);
                const unsigned held = p.held, released = p.released;
                jim_curve_play_set(&p, &c);
                jim_curve_play_moved(&e, &p, held, released);
            }
            const q31 want = jim_adsr_tick(&a, &shape), got = jim_curve_tick(&e, &p);
            if (got != want || jim_curve_silent(&e) != (a.stage == JIM_ADSR_IDLE)) {
                CHECK_EQ_I(got, want);
                CHECK_EQ_I(jim_curve_silent(&e), a.stage == JIM_ADSR_IDLE);
                return;
            }
            hash = test_hash_stereo(hash, &got, &got, 1);
        }
    }
    CHECK(hash != TEST_HASH_START);
    /* the same curve by the short way (jim_voices_init's) */
    jim_curve c;
    jim_curve_play p = { 0 }, q = { 0 };
    jim_curve_classic(&c, 5570, 26541, 22936, 25230);
    jim_curve_play_set(&p, &c);
    jim_curve_play_classic(&q, 5570, 26541, 22936, 25230);
    for (unsigned s = 0; s < JIM_CURVE_STAGES; s++) {
        CHECK_EQ_I(q.target[s], p.target[s]);
        CHECK_EQ_I(q.rate[s], p.rate[s]);
        CHECK_EQ_I(q.kind[s], p.kind[s]);
        CHECK_EQ_I(q.kind[s + JIM_CURVE_STAGES], p.kind[s + JIM_CURVE_STAGES]);
        CHECK_EQ_I(q.next[s], p.next[s]);
    }
    CHECK_EQ_I(q.held, p.held);
    CHECK_EQ_I(q.released, p.released);
}

/* ---- what the core refuses ---- */

static void test_limits(void)
{
    jim_curve good = { .held = 2, .released = 1 };
    good.segment[0] = seg(JIM_CURVE_LINE, Q31_MAX, JIM_CURVE_STEP_MIN);
    good.segment[1] = seg(JIM_CURVE_EASE, Q31_MAX / 3, JIM_CURVE_FACTOR_MAX);
    good.segment[2] = seg(JIM_CURVE_FALL, 0, 0);
    CHECK(jim_curve_ok(&good));
    CHECK(jim_curve_same(&good, &good));
    jim_curve c = good;
    c.held = 0;
    CHECK(!jim_curve_ok(&c)); /* nothing held */
    c = good;
    c.released = 0;
    CHECK(!jim_curve_ok(&c)); /* nothing after the release */
    c = good;
    c.held = 7;
    c.released = 2;
    CHECK(!jim_curve_ok(&c)); /* too many */
    c = good;
    c.loop = 3;
    CHECK(!jim_curve_ok(&c)); /* a loop to a segment that isn't held */
    c.loop = 2;
    CHECK(jim_curve_ok(&c));
    CHECK(!jim_curve_same(&c, &good));
    c = good;
    c.zero = 1;
    CHECK(!jim_curve_ok(&c));
    c = good;
    c.segment[1].zero[2] = 1;
    CHECK(!jim_curve_ok(&c));
    c = good;
    c.segment[0].kind = 0;
    CHECK(!jim_curve_ok(&c));
    c.segment[0].kind = 5;
    CHECK(!jim_curve_ok(&c));
    c = good;
    c.segment[0].target = -1;
    CHECK(!jim_curve_ok(&c)); /* a level below nothing */
    c = good;
    c.segment[0].rate = JIM_CURVE_STEP_MIN - 1;
    CHECK(!jim_curve_ok(&c)); /* a line slower than a minute */
    c = good;
    c.segment[1].rate = JIM_CURVE_FACTOR_MAX + 1;
    CHECK(!jim_curve_ok(&c)); /* a fall slower than a minute */
    c.segment[1].rate = -1;
    CHECK(!jim_curve_ok(&c));
    c = good;
    c.segment[2].target = 1;
    CHECK(!jim_curve_ok(&c)); /* it must end at nothing */
    c = good;
    c.segment[1] = seg(JIM_CURVE_HOLD, 0, 10);
    CHECK(!jim_curve_ok(&c)); /* nothing to wait at */
    c.loop = 1;
    CHECK(jim_curve_ok(&c)); /* a loop needs no wait */
    c.segment[1].rate = JIM_CURVE_HOLD_MAX + 1;
    CHECK(!jim_curve_ok(&c));
    c.segment[1].rate = 0;
    CHECK(!jim_curve_ok(&c));
    c = good;
    c.segment[2] = seg(JIM_CURVE_HOLD, 0, 10);
    CHECK(!jim_curve_ok(&c)); /* a HOLD can't be the end */
    c = good;
    c.segment[5].rate = 1;
    CHECK(!jim_curve_ok(&c)); /* an unused segment must be zero */
    /* the classic curve is valid over its knobs' whole travel */
    for (int32_t k = 0; k <= Q15_MAX; k += 1023) {
        jim_curve_classic(&c, (q15)k, (q15)(Q15_MAX - k), (q15)k, (q15)k);
        CHECK(jim_curve_ok(&c));
    }
    jim_curve_classic(&c, -5, -5, -5, -5); /* below 0 counts as 0 */
    CHECK(jim_curve_ok(&c));
    CHECK_EQ_I(c.segment[1].target, 0);
}

/* ---- a general shape ---- */

/* A soft rise, a hold, a two-stage decay, a wait; a two-stage release. */
static jim_curve general(void)
{
    jim_curve c = { .held = 4, .released = 2 };
    c.segment[0] = seg(JIM_CURVE_EASE, Q31_MAX, jim_curve_fall_factor(20000));
    c.segment[1] = seg(JIM_CURVE_HOLD, 0, jim_curve_hold_ticks(30000));
    c.segment[2] = seg(JIM_CURVE_FALL, Q31_MAX / 2, jim_curve_fall_factor(40000));
    c.segment[3] = seg(JIM_CURVE_LINE, Q31_MAX / 5, jim_curve_line_step(300000));
    c.segment[4] = seg(JIM_CURVE_LINE, Q31_MAX / 16, jim_curve_line_step(50000));
    c.segment[5] = seg(JIM_CURVE_FALL, 0, jim_curve_fall_factor(100000));
    return c;
}

#define GENERAL_HASH 0x9b6de9b1u /* FNV-1a of the general curve's levels: the same on the host and the Blackfin */

/* The general curve played through, released from every stage in turn: the level never jumps by more than the
 * steepest segment allows in a tick (no click), it ends at exactly 0, and the whole hashes the same everywhere. */
static void test_general_shape(void)
{
    const jim_curve c = general();
    CHECK(jim_curve_ok(&c));
    jim_curve_play p = { 0 };
    jim_curve_play_set(&p, &c);
    uint32_t hash = TEST_HASH_START;
    q31 steepest = 0;
    for (int release_at = 1; release_at < 700; release_at += 23) {
        jim_curve_at e = { 0 };
        jim_curve_gate_on(&e, JIM_CURVE_SPEED_ONE);
        q31 last = 0;
        int ticks = 0;
        while (!jim_curve_silent(&e) && ticks < 4000) {
            if (ticks == release_at) {
                jim_curve_gate_off(&e, &p);
            }
            const q31 level = jim_curve_tick(&e, &p);
            const q31 jump = level > last ? level - last : last - level;
            steepest = jump > steepest ? jump : steepest;
            CHECK(level >= 0);
            hash = test_hash_stereo(hash, &level, &level, 1);
            last = level;
            ticks++;
        }
        CHECK(jim_curve_silent(&e));
        CHECK_EQ_I(last, 0);
        CHECK(ticks > release_at && ticks < 4000);
    }
    /* the steepest thing in it is the 20 ms ease's first tick: under a quarter of full scale */
    CHECK(steepest < Q31_MAX / 4);
    if (hash != GENERAL_HASH) {
        test_print("     general curve hash ");
        test_print_hex(hash);
        test_print("\n");
    }
    CHECK(hash == GENERAL_HASH);
}

/* A new gate on a sounding voice starts the held part from the level it is at. */
static void test_retrigger_from_where_it_is(void)
{
    const jim_curve c = general();
    jim_curve_play p = { 0 };
    jim_curve_play_set(&p, &c);
    jim_curve_at e = { 0 };
    jim_curve_gate_on(&e, JIM_CURVE_SPEED_ONE);
    for (int i = 0; i < 600; i++) {
        jim_curve_tick(&e, &p);
    }
    CHECK_EQ_I(e.level, Q31_MAX / 5); /* waiting */
    jim_curve_gate_off(&e, &p);
    for (int i = 0; i < 20; i++) {
        jim_curve_tick(&e, &p);
    }
    const q31 mid = e.level;
    CHECK(mid > 0 && mid < Q31_MAX / 5);
    jim_curve_gate_on(&e, JIM_CURVE_SPEED_ONE);
    CHECK_EQ_I(e.level, mid);
    const q31 next = jim_curve_tick(&e, &p);
    CHECK(next > mid && next - mid < Q31_MAX / 4);
}

/* The held part goes round while the key is down, and the release still leaves from wherever it is. */
static void test_loop(void)
{
    jim_curve c = { .held = 3, .released = 1, .loop = 2 };
    c.segment[0] = seg(JIM_CURVE_LINE, Q31_MAX, Q31_MAX / 4);
    c.segment[1] = seg(JIM_CURVE_LINE, Q31_MAX / 2, Q31_MAX / 8);
    c.segment[2] = seg(JIM_CURVE_LINE, Q31_MAX, Q31_MAX / 8);
    c.segment[3] = seg(JIM_CURVE_FALL, 0, jim_curve_fall_factor(20000));
    CHECK(jim_curve_ok(&c));
    jim_curve_play p = { 0 };
    jim_curve_play_set(&p, &c);
    jim_curve_at e = { 0 };
    jim_curve_gate_on(&e, JIM_CURVE_SPEED_ONE);
    int tops = 0, bottoms = 0;
    for (int i = 0; i < 600; i++) {
        const q31 level = jim_curve_tick(&e, &p);
        tops += level == Q31_MAX;
        bottoms += level == Q31_MAX / 2;
        CHECK(level >= Q31_MAX / 4 - 1);
        CHECK(e.stage >= 1 && e.stage <= 3); /* never the wait */
    }
    CHECK(tops > 20 && bottoms > 20);
    jim_curve_gate_off(&e, &p);
    int ticks = 0;
    while (!jim_curve_silent(&e) && ticks++ < 1000) {
        jim_curve_tick(&e, &p);
    }
    CHECK(jim_curve_silent(&e));
}

/* A curve changed under a voice: the same segment where there is one, else the wait, or the last released one. */
static void test_changed_under_a_voice(void)
{
    const jim_curve big = general();
    jim_curve small;
    jim_curve_classic(&small, 0, 0, 16384, 0);
    jim_curve_play p = { 0 };
    jim_curve_play_set(&p, &big);
    jim_curve_at e = { 0 };
    jim_curve_gate_on(&e, JIM_CURVE_SPEED_ONE);
    for (int i = 0; i < 100; i++) {
        jim_curve_tick(&e, &p);
    }
    CHECK_EQ_I(e.stage, 3); /* the third held segment: the classic curve has two */
    jim_curve_play_set(&p, &small);
    jim_curve_play_moved(&e, &p, big.held, big.released);
    CHECK_EQ_I(e.stage, 3); /* its wait */
    CHECK_EQ_I(jim_curve_tick(&e, &p), q15_to_q31(16384));
    jim_curve_play_set(&p, &big);
    jim_curve_play_moved(&e, &p, small.held, small.released);
    CHECK_EQ_I(e.stage, 5); /* the wait of the bigger one */
    jim_curve_gate_off(&e, &p);
    for (int i = 0; i < 40; i++) {
        jim_curve_tick(&e, &p);
    }
    CHECK_EQ_I(e.stage, 7); /* its second released segment: the classic curve has one */
    jim_curve_play_set(&p, &small);
    jim_curve_play_moved(&e, &p, big.held, big.released);
    CHECK_EQ_I(e.stage, 4);
    for (int i = 0; i < 40 && !jim_curve_silent(&e); i++) {
        jim_curve_tick(&e, &p);
    }
    CHECK(jim_curve_silent(&e));
    jim_curve_play_moved(&e, &p, small.held, small.released); /* a silent voice stays silent */
    CHECK(jim_curve_silent(&e));
}

/* A voice at twice the speed is at every second level of the curve as written; at half, it takes each level on
 * every second tick; and it ends as one at speed one does. The speeds are an eighth of an octave apart. */
static void test_speed(void)
{
    const jim_curve c = general();
    jim_curve_play p = { 0 };
    jim_curve_play_set(&p, &c);
    const unsigned twice = jim_curve_speed_for(1 << 16), half = jim_curve_speed_for(-(1 << 16));
    CHECK_EQ_I(jim_curve_speed_q8[twice], 512);
    CHECK_EQ_I(jim_curve_speed_q8[half], 128);
    CHECK_EQ_I(jim_curve_speed_for(0), JIM_CURVE_SPEED_ONE);
    CHECK_EQ_I(jim_curve_speed_for(4000), JIM_CURVE_SPEED_ONE);  /* under a sixteenth of an octave: as written */
    CHECK_EQ_I(jim_curve_speed_for(4100), JIM_CURVE_SPEED_UNITY + 1u);
    CHECK_EQ_I(jim_curve_speed_for(-(9 << 16)), 1);              /* kept within 1/16 .. 4 times */
    CHECK_EQ_I(jim_curve_speed_for(9 << 16), JIM_CURVE_SPEEDS);
    CHECK_EQ_I(jim_curve_speed_q8[1], 16);
    CHECK_EQ_I(jim_curve_speed_q8[JIM_CURVE_SPEEDS], 1024);
    for (unsigned k = 2; k <= JIM_CURVE_SPEEDS; k++) {
        CHECK(jim_curve_speed_q8[k] > jim_curve_speed_q8[k - 1u]);
    }
    jim_curve_at one_x = { 0 }, two_x = { 0 }, half_x = { 0 };
    jim_curve_gate_on(&one_x, JIM_CURVE_SPEED_ONE);
    jim_curve_gate_on(&two_x, twice);
    CHECK(two_x.stage >= JIM_CURVE_STAGES);
    for (int i = 0; i < 400; i++) {
        if (i == 150) {
            jim_curve_gate_off(&one_x, &p);
            jim_curve_gate_off(&two_x, &p);
        }
        jim_curve_play_tick(&p);
        jim_curve_tick(&one_x, &p);
        const q31 second = jim_curve_tick(&one_x, &p);
        CHECK_EQ_I(jim_curve_tick(&two_x, &p), second);
        CHECK_EQ_I(jim_curve_silent(&two_x), jim_curve_silent(&one_x));
    }
    CHECK(jim_curve_silent(&two_x));
    one_x = (jim_curve_at){ 0 };
    p.clock = 0;
    jim_curve_gate_on(&one_x, JIM_CURVE_SPEED_ONE);
    jim_curve_gate_on(&half_x, half);
    for (int i = 0; i < 300; i++) {
        if (i == 150) {
            jim_curve_gate_off(&one_x, &p);
            jim_curve_gate_off(&half_x, &p);
        }
        const q31 before = half_x.level, level = jim_curve_tick(&one_x, &p);
        jim_curve_play_tick(&p);
        CHECK_EQ_I(jim_curve_tick(&half_x, &p), before);
        jim_curve_play_tick(&p);
        CHECK_EQ_I(jim_curve_tick(&half_x, &p), level);
    }
    /* over any run of ticks a voice has taken floor(n * s / 256) steps, the clock wrapping included: a HOLD of 1000
     * ticks, at every speed, ends on the tick that makes it 1000 */
    jim_curve hold = { .held = 2, .released = 1 };
    hold.segment[0] = seg(JIM_CURVE_HOLD, 0, 1000);
    hold.segment[1] = seg(JIM_CURVE_LINE, Q31_MAX, Q31_MAX);
    hold.segment[2] = seg(JIM_CURVE_FALL, 0, 0);
    CHECK(jim_curve_ok(&hold));
    jim_curve_play_set(&p, &hold);
    for (unsigned k = 1; k <= JIM_CURVE_SPEEDS; k++) {
        jim_curve_at e = { 0 };
        p.clock = (uint16_t)(65536u - 300u * k); /* it wraps on the way */
        const uint32_t from = p.clock, speed = jim_curve_speed_q8[k];
        jim_curve_gate_on(&e, k);
        uint32_t n = 0;
        while (e.stage == 1u + JIM_CURVE_STAGES && n < 100000u) {
            jim_curve_play_tick(&p);
            jim_curve_tick_paced(&e, &p); /* what jim_curve_tick calls for a paced stage */
            n++;
        }
        const uint32_t taken = (uint32_t)(((uint64_t)(from + n) * speed) >> 8) - ((from * speed) >> 8);
        const uint32_t a_tick_less = (uint32_t)(((uint64_t)(from + n - 1u) * speed) >> 8) - ((from * speed) >> 8);
        CHECK(taken >= 1000u && a_tick_less < 1000u);
    }
    /* the ends of the speed's range run to silence too */
    jim_curve_play_set(&p, &c);
    jim_curve_at slow = { 0 }, fast = { 0 };
    jim_curve_gate_on(&slow, 1);
    jim_curve_gate_on(&fast, JIM_CURVE_SPEEDS);
    int slow_ticks = 0, fast_ticks = 0;
    for (int i = 0; i < 20000; i++) {
        if (i == 5) {
            jim_curve_gate_off(&slow, &p);
            jim_curve_gate_off(&fast, &p);
        }
        slow_ticks += !jim_curve_silent(&slow);
        fast_ticks += !jim_curve_silent(&fast);
        jim_curve_play_tick(&p);
        CHECK(jim_curve_tick(&slow, &p) >= 0);
        CHECK(jim_curve_tick(&fast, &p) >= 0);
    }
    CHECK(jim_curve_silent(&slow) && jim_curve_silent(&fast));
    CHECK(slow_ticks > 20 * fast_ticks);
}

/* ---- rates from times ---- */

static uint32_t ticks_to_fall(q31 factor)
{
    q31 level = Q31_MAX;
    uint32_t ticks = 0;
    while (level > Q31_MAX / 1000 && ticks < 200000u) {
        level = q31_mul_q31(level, factor);
        ticks++;
    }
    return ticks;
}

/* A time's rate takes that time, within 1 % and two ticks; the knob forms are the tables'; the shown times are the
 * measured ones within 2 % and a tick (726 us). */
static void test_rates(void)
{
    static const uint32_t times[] = { 5000u, 8000u, 20000u, 100000u, 1000000u, 10000000u, 60000000u };
    for (unsigned i = 0; i < sizeof times / sizeof times[0]; i++) {
        const uint32_t want = times[i] / 64u * 441u / 5000u; /* ticks */
        const uint32_t fall = ticks_to_fall(jim_curve_fall_factor(times[i]));
        CHECK(fall + fall / 100u + 2u >= want && want + want / 100u + 2u >= fall);
        const uint32_t line = (uint32_t)Q31_MAX / (uint32_t)jim_curve_line_step(times[i]) + 1u;
        CHECK(line + line / 100u + 1u >= want && want + want / 100u + 1u >= line);
        CHECK_EQ_I(jim_curve_hold_ticks(times[i]), want > 65535u ? 65535u : want);
        CHECK(jim_curve_fall_factor(times[i]) <= JIM_CURVE_FACTOR_MAX);
        CHECK(jim_curve_line_step(times[i]) >= JIM_CURVE_STEP_MIN);
    }
    CHECK_EQ_I(jim_curve_line_step(0), Q31_MAX);
    CHECK_EQ_I(jim_curve_hold_ticks(0), 1);
    CHECK_EQ_I(jim_curve_fall_factor(0), jim_curve_fall_factor(5000));
    CHECK_EQ_I(jim_curve_fall_factor(0xFFFFFFFFu), jim_curve_fall_factor(60000000u));
    CHECK_EQ_I(jim_curve_line_step(0xFFFFFFFFu), jim_curve_line_step(60000000u));
    for (int32_t knob = 0; knob <= Q15_MAX; knob += 2047) {
        const uint32_t shown_line = jim_curve_line_knob_us((q15)knob);
        const uint32_t line = ((uint32_t)Q31_MAX / (uint32_t)jim_curve_line_step_knob((q15)knob) + 1u) * 32000u / 441u * 10u;
        CHECK(line + line / 50u + 726u >= shown_line && shown_line + shown_line / 50u + 726u >= line);
        const uint32_t shown_fall = jim_curve_fall_knob_us((q15)knob);
        const uint32_t fall = ticks_to_fall(jim_curve_fall_factor_knob((q15)knob)) * 32000u / 441u * 10u;
        CHECK(fall + fall / 50u + 726u >= shown_fall && shown_fall + shown_fall / 50u + 726u >= fall);
    }
    CHECK(jim_curve_line_knob_us(0) == 1000u);
    CHECK(jim_curve_line_knob_us(Q15_MAX) > 9900000u && jim_curve_line_knob_us(Q15_MAX) < 10100000u);
    CHECK(jim_curve_fall_knob_us(0) == 5000u);
    CHECK_EQ_I(jim_curve_exp2_q16(0), 65536);
    CHECK_EQ_I(jim_curve_exp2_q16(3u << 16), 8 * 65536);
}

#ifdef JIM_TEST_HOST
#include <math.h>

/* The factor for a time against the real exponential: within 0.5 % of the time, 5 ms to a minute. */
static void test_fall_factor_reference(void)
{
    double worst = 0.0;
    for (uint32_t us = 5200u; us <= 60000000u; us += us / 13u + 1u) {
        const double ticks = (double)(us / 64u * 441u / 5000u);
        const double got = log(1000.0) / -log(jim_curve_fall_factor(us) / 2147483648.0);
        const double off = fabs(got - ticks) / ticks;
        worst = off > worst ? off : worst;
    }
    CHECK(worst < 0.005);
    for (uint32_t x = 0; x < (4u << 16); x += 997u) {
        const double want = pow(2.0, x / 65536.0) * 65536.0;
        CHECK(fabs(jim_curve_exp2_q16(x) - want) / want < 0.0003);
    }
}
#endif

int main(void)
{
    test_print("test_curve\n");
    RUN(test_kinds_against_reference);
    RUN(test_hold_and_instant);
    RUN(test_classic_is_the_four_stage_envelope);
    RUN(test_limits);
    RUN(test_general_shape);
    RUN(test_retrigger_from_where_it_is);
    RUN(test_loop);
    RUN(test_changed_under_a_voice);
    RUN(test_speed);
    RUN(test_rates);
#ifdef JIM_TEST_HOST
    RUN(test_fall_factor_reference);
#endif
    return test_summary();
}
