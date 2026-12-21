/* jim/anim.h (issue #114): the multiply against its 64-bit definition, the curves against their formulas, the tween
 * and the spring by what they promise. On the host and on the Blackfin (the same integer code); the references in
 * floating point on the host only. */
#include "jim/anim.h"
#include "support/test.h"

/* round(a * b / 2^14), a half up: the obvious 64-bit definition jim_anim_mul must match. */
static int32_t reference_mul(int32_t a, int32_t b)
{
    const int64_t p = (int64_t)a * b + (1 << 13);
    return (int32_t)(p >= 0 ? p >> 14 : -((-p + 16383) >> 14));
}

static void test_mul_exact(void)
{
    static const int32_t as[] = { 0, 1, -1, 8191, 8192, -8192, -8193, 16383, 16384, -16385, 123456, -987654,
                                  (1 << 29) - 1, -(1 << 29) + 1, 33554431, -33554432 };
    static const int32_t bs[] = { 0, 1, -1, 2, 8192, -8192, 16383, 16384, -16384, 30000, 32768, -32768 };
    for (unsigned i = 0; i < sizeof as / sizeof as[0]; i++) {
        for (unsigned j = 0; j < sizeof bs / sizeof bs[0]; j++) {
            CHECK_EQ_I(jim_anim_mul(as[i], bs[j]), reference_mul(as[i], bs[j]));
        }
    }
    /* a sweep: a pseudo-random walk over the whole range */
    uint32_t r = 12345u;
    for (int n = 0; n < 20000; n++) {
        r = r * 1664525u + 1013904223u;
        const int32_t a = (int32_t)(r >> 2) - (1 << 29) + 1; /* within +-2^29 */
        r = r * 1664525u + 1013904223u;
        const int32_t b = (int32_t)(r >> 16) - 32768; /* within +-2^15 */
        if (jim_anim_mul(a, b) != reference_mul(a, b)) {
            CHECK_EQ_I(jim_anim_mul(a, b), reference_mul(a, b));
            break;
        }
    }
}

static void test_mix_and_progress(void)
{
    CHECK_EQ_I(jim_anim_mix(10, 110, 0), 10);
    CHECK_EQ_I(jim_anim_mix(10, 110, JIM_ANIM_ONE), 110);
    CHECK_EQ_I(jim_anim_mix(10, 110, JIM_ANIM_ONE / 2), 60);
    CHECK_EQ_I(jim_anim_mix(-300, 300, JIM_ANIM_ONE / 4), -150);
    CHECK_EQ_I(jim_anim_progress(1000, 1000, 200), 0);
    CHECK_EQ_I(jim_anim_progress(1100, 1000, 200), JIM_ANIM_ONE / 2);
    CHECK_EQ_I(jim_anim_progress(1200, 1000, 200), JIM_ANIM_ONE);
    CHECK_EQ_I(jim_anim_progress(5000, 1000, 200), JIM_ANIM_ONE);
    CHECK_EQ_I(jim_anim_progress(900, 1000, 200), 0);        /* not started */
    CHECK_EQ_I(jim_anim_progress(1000, 1000, 0), JIM_ANIM_ONE); /* no time: there already */
    CHECK_EQ_I(jim_anim_progress(50u, 0xFFFFFFF6u, 120), JIM_ANIM_ONE / 2); /* across the clock's wrap */
    CHECK_EQ_I(jim_anim_progress(300000u, 0u, 600000u), JIM_ANIM_ONE / 2); /* a long one: no overflow */
}

static void test_ease_ends_and_order(void)
{
    for (int c = JIM_EASE_LINEAR; c <= JIM_EASE_IN_OUT; c++) {
        CHECK_EQ_I(jim_ease(c, 0), 0);
        CHECK_EQ_I(jim_ease(c, JIM_ANIM_ONE), JIM_ANIM_ONE);
        CHECK_EQ_I(jim_ease(c, -5), 0);                      /* clamped */
        CHECK_EQ_I(jim_ease(c, JIM_ANIM_ONE + 5), JIM_ANIM_ONE);
        int32_t last = 0;
        for (int32_t t = 0; t <= JIM_ANIM_ONE; t += 64) {     /* never goes back, never leaves 0..1 */
            const int32_t e = jim_ease(c, t);
            CHECK(e >= last && e <= JIM_ANIM_ONE);
            last = e;
        }
    }
    CHECK_EQ_I(jim_ease(JIM_EASE_IN_OUT, JIM_ANIM_ONE / 2), JIM_ANIM_ONE / 2);
    CHECK(jim_ease(JIM_EASE_IN, JIM_ANIM_ONE / 4) < JIM_ANIM_ONE / 4);  /* slow first */
    CHECK(jim_ease(JIM_EASE_OUT, JIM_ANIM_ONE / 4) > JIM_ANIM_ONE / 4); /* fast first */
}

/* The curves against their formulas, within 4 / 16384. */
static void test_ease_reference(void)
{
    for (int32_t ti = 0; ti <= JIM_ANIM_ONE; ti += 37) {
        const double t = ti / 16384.0, u = 1.0 - t;
        const double want[4] = { t, t * t * t, 1.0 - u * u * u,
                                 t < 0.5 ? 4.0 * t * t * t : 1.0 - (2.0 * u) * (2.0 * u) * (2.0 * u) / 2.0 };
        for (int c = 0; c < 4; c++) {
            const double got = jim_ease(c, ti) / 16384.0;
            const double off = got - want[c];
            if (off > 4.0 / 16384.0 || off < -4.0 / 16384.0) {
                CHECK_EQ_I(jim_ease(c, ti), (int)(want[c] * 16384.0));
                return;
            }
        }
    }
}

static void test_tween(void)
{
    jim_tween t;
    jim_tween_set(&t, 40);
    CHECK_EQ_I(jim_tween_value(&t, 0), 40);
    CHECK(!jim_tween_moving(&t, 0));
    jim_tween_to(&t, 1000, 140, 200, JIM_EASE_LINEAR);
    CHECK_EQ_I(jim_tween_value(&t, 1000), 40);
    CHECK_EQ_I(jim_tween_value(&t, 1100), 90);
    CHECK(jim_tween_moving(&t, 1100));
    CHECK_EQ_I(jim_tween_value(&t, 1200), 140);
    CHECK(!jim_tween_moving(&t, 1200));
    CHECK_EQ_I(jim_tween_value(&t, 99999), 140);
    /* turned around halfway: it starts back from where it is, no jump */
    jim_tween_to(&t, 2000, 0, 100, JIM_EASE_OUT);
    jim_tween_to(&t, 2050, 200, 100, JIM_EASE_OUT);
    const int32_t at = jim_tween_value(&t, 2050);
    CHECK(at > 0 && at < 140);
    CHECK(jim_tween_value(&t, 2051) >= at);
    CHECK_EQ_I(jim_tween_value(&t, 2150), 200);
}

/* A step from 0 to 1000, settled in 200 ms, stepped at the panel's 42 frames a second: it rises without overshooting,
 * is within 2 % by 200 ms, and comes to rest exactly soon after. */
static void test_spring_step(void)
{
    jim_spring s;
    jim_spring_set(&s, 0, 0);
    CHECK(!jim_spring_moving(&s));
    s.target = 1000;
    CHECK(jim_spring_moving(&s));
    int32_t last = 0, at200 = -1;
    uint32_t now = 0, rest = 0;
    while (now < 5000u) {
        now += 24u;
        const int32_t v = jim_spring_step(&s, now, 200);
        CHECK(v >= last && v <= 1000); /* never back, never past */
        last = v;
        if (at200 < 0 && now >= 200u) {
            at200 = v;
        }
        if (!jim_spring_moving(&s)) {
            rest = now;
            break;
        }
    }
    CHECK_EQ_I(s.value, 1000);
    CHECK(at200 >= 975 && at200 <= 995); /* 1 - 7 e^-6: 98.3 % */
    CHECK(rest > 200u && rest < 600u);
}

/* The same step against the closed form of a critically damped spring, 1 - (1 + w t) e^(-w t), w = 6 / settle. */
static void test_spring_reference(void)
{
    static const int settles[] = { 50, 200, 1000, 6000 };
    for (unsigned k = 0; k < 4; k++) {
        jim_spring s;
        jim_spring_set(&s, 0, 0);
        s.target = 10000;
        double worst = 0.0;
        for (uint32_t now = 16u; now <= (uint32_t)settles[k]; now += 16u) {
            jim_spring_step(&s, now, settles[k]);
            const double wt = 6.0 * now / settles[k];
            double e = 1.0, term = 1.0; /* exp(-wt) by its series, no libm */
            for (int n = 1; n < 40; n++) {
                term *= -wt / n;
                e += term;
            }
            const double want = 10000.0 * (1.0 - (1.0 + wt) * e);
            const double off = s.value - want;
            worst = off > worst ? off : -off > worst ? -off : worst;
        }
        CHECK(worst < 150.0); /* 1.5 % of the step: the approximation of exp and the stepping */
    }
}

static void test_spring_follows_and_edges(void)
{
    jim_spring s;
    jim_spring_set(&s, 100, -500);
    s.target = 500;
    jim_spring_step(&s, 120, 200);
    CHECK(s.value > -500 && s.value < 500);
    s.target = -500; /* turned around: it keeps its speed a moment (a rise, no jump), then comes back, never past */
    const int32_t before = s.value;
    jim_spring_step(&s, 128, 200);
    CHECK(s.value >= before && s.value < before + 100);
    for (uint32_t now = 144u; now < 3000u; now += 16u) {
        jim_spring_step(&s, now, 100);
        CHECK(s.value >= -500);
    }
    CHECK_EQ_I(s.value, -500);
    CHECK(!jim_spring_moving(&s));
    /* the clock going back does nothing; a long gap counts as a second */
    jim_spring_set(&s, 5000, 0);
    s.target = 100;
    CHECK_EQ_I(jim_spring_step(&s, 4000, 100), 0);
    CHECK_EQ_I(jim_spring_step(&s, 60000, 100), 100);
    /* the ends of the range, slow and fast smoothing: no overflow, it arrives */
    jim_spring_set(&s, 0, -JIM_SPRING_RANGE);
    s.target = JIM_SPRING_RANGE;
    for (uint32_t now = 24u; now < 40000u; now += 24u) {
        jim_spring_step(&s, now, 12000);
        CHECK(s.value >= -JIM_SPRING_RANGE && s.value <= JIM_SPRING_RANGE);
    }
    CHECK_EQ_I(s.value, JIM_SPRING_RANGE);
    jim_spring_set(&s, 0, JIM_SPRING_RANGE);
    s.target = -JIM_SPRING_RANGE;
    jim_spring_step(&s, 1000, 48);
    CHECK_EQ_I(s.value, -JIM_SPRING_RANGE);
    /* a slow spring a few units off still creeps in and rests (the fraction it keeps) */
    jim_spring_set(&s, 0, 0);
    s.target = 3;
    uint32_t now = 0;
    while (jim_spring_moving(&s) && now < 20000u) {
        now += 24u;
        jim_spring_step(&s, now, 12000);
    }
    CHECK_EQ_I(s.value, 3);
    CHECK(now < 20000u);
}

int main(void)
{
    RUN(test_mul_exact);
    RUN(test_mix_and_progress);
    RUN(test_ease_ends_and_order);
    RUN_HOST(test_ease_reference);
    RUN(test_tween);
    RUN(test_spring_step);
    RUN_HOST(test_spring_reference);
    RUN(test_spring_follows_and_edges);
    return test_summary();
}
