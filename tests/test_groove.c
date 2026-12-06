/*
 * Groove (jim/dsp/groove.h, ADR 0014): its arithmetic against the obvious definitions with division, over every value
 * it takes (the percent, the velocity) or a sweep of song ticks (the place in the bar, at every meter); the tables at
 * 0, 100 and -100; the human jitter the same every time and within its bounds; the queue keeping order.
 */
#include <stddef.h>

#include "jim/dsp/groove.h"
#include "support/test.h"

/* round(x / 100), half up */
static uint32_t reference_percent(uint32_t x)
{
    return (x + 50u) / 100u;
}

static void test_percent(void)
{
    for (uint32_t x = 0; x <= 12800u; x++) {
        if (jim_groove_percent(x) != reference_percent(x)) {
            CHECK_EQ_I(jim_groove_percent(x), reference_percent(x));
            return;
        }
    }
}

/* A groove with a distinct delay and scale in each slot, so the slot chosen shows. */
static jim_groove numbered(void)
{
    jim_groove g = { 0 };
    g.amount = 100;
    for (uint32_t i = 0; i < JIM_GROOVE_SLOTS; i++) {
        g.delay[i] = (uint8_t)i;
        g.scale[i] = (uint8_t)(100u + i);
    }
    return g;
}

static uint32_t reference_slot(uint32_t tick, uint32_t beats)
{
    const uint32_t beat = tick / 96u;
    return ((beat % beats) & 1u) * 4u + (tick % 96u) / 24u;
}

static void test_place(void)
{
    const jim_groove g = numbered();
    static const uint32_t starts[] = { 0u, 1000003u, 0x7FFFFF00u, 0xFFFFF000u };
    for (uint32_t b = 1; b <= 16u; b++) {
        for (uint32_t s = 0; s < 4u; s++) {
            for (uint32_t t = starts[s]; t - starts[s] < 4000u; t += 7u) {
                const jim_groove_hit h = jim_groove_at(&g, t, b);
                const uint32_t want = reference_slot(t, b);
                if (h.delay != want || h.scale != 100u + want || h.soften) {
                    CHECK_EQ_I(h.delay, want);
                    test_print("    tick ");
                    test_print_int(t);
                    test_print(" beats ");
                    test_print_int(b);
                    test_print("\n");
                    return;
                }
            }
        }
    }
    /* in 3/4 the bar's first beat is a "1" every bar: the table's first half */
    CHECK_EQ_I(jim_groove_at(&g, 3u * 96u, 3).delay, 0);
    CHECK_EQ_I(jim_groove_at(&g, 2u * 96u + 24u, 3).delay, 1);
    CHECK_EQ_I(jim_groove_at(&g, 96u + 48u, 3).delay, 6);
    /* null or amount 0: none */
    const jim_groove_hit none = jim_groove_at(NULL, 24, 4);
    CHECK_EQ_I(none.delay, 0);
    CHECK_EQ_I(none.scale, JIM_GROOVE_UNITY);
    jim_groove off = g;
    off.amount = 0;
    CHECK_EQ_I(jim_groove_at(&off, 24, 4).delay, 0);
}

static void test_resolve(void)
{
    jim_groove g;
    for (uint8_t t = 0; t < JIM_GROOVE_TYPES; t++) { /* 0: changes nothing */
        jim_groove_resolve(&g, t, 0);
        for (uint32_t i = 0; i < JIM_GROOVE_SLOTS; i++) {
            CHECK_EQ_I(g.delay[i], 0);
            CHECK_EQ_I(g.scale[i], JIM_GROOVE_UNITY);
        }
        CHECK_EQ_I(g.human_ticks, 0);
        CHECK_EQ_I(g.human_velocity, 0);
    }
    jim_groove_resolve(&g, JIM_GROOVE_SWING16, 100); /* 2:1 sixteenths */
    CHECK_EQ_I(g.delay[0], 0);
    CHECK_EQ_I(g.delay[1], 8);
    CHECK_EQ_I(g.scale[1], 112);
    jim_groove_resolve(&g, JIM_GROOVE_SWING16, 50);
    CHECK_EQ_I(g.delay[1], 4);
    CHECK_EQ_I(g.scale[1], 120);
    jim_groove_resolve(&g, JIM_GROOVE_SWING16, -100); /* mirrored: the on-steps late */
    CHECK_EQ_I(g.amount, -100);
    CHECK_EQ_I(g.delay[0], 8);
    CHECK_EQ_I(g.delay[1], 0);
    CHECK_EQ_I(g.scale[0], 112);
    CHECK_EQ_I(g.scale[1], 128);
    jim_groove_resolve(&g, JIM_GROOVE_ACCENT, -100); /* the weak steps strong */
    CHECK_EQ_I(g.scale[0], 64);
    CHECK_EQ_I(g.scale[1], 128);
    CHECK_EQ_I(g.delay[1], 0);
    jim_groove_resolve(&g, JIM_GROOVE_SWING8, 250); /* clamped */
    CHECK_EQ_I(g.amount, 100);
    CHECK_EQ_I(g.delay[2], 16);
    jim_groove_resolve(&g, JIM_GROOVE_TYPES, 50); /* unknown: none */
    CHECK_EQ_I(g.amount, 0);
    CHECK_EQ_I(g.delay[1], 0);
    jim_groove_resolve(&g, JIM_GROOVE_HUMAN, -50);
    CHECK_EQ_I(g.human_ticks, 3);
    CHECK_EQ_I(g.human_velocity, 12);
}

static void test_velocity(void)
{
    for (uint32_t v = 1; v <= 127u; v++) {
        for (uint32_t s = 0; s <= 128u; s++) {
            for (uint32_t soft = 0; soft <= 24u; soft += 3u) {
                const jim_groove_hit h = { 0, (uint8_t)s, (uint8_t)soft };
                int32_t want = (int32_t)((v * s + 64u) / 128u) - (int32_t)soft;
                want = want < 1 ? 1 : want > 127 ? 127 : want;
                if (jim_groove_velocity((uint8_t)v, h) != want) {
                    CHECK_EQ_I(jim_groove_velocity((uint8_t)v, h), want);
                    return;
                }
            }
        }
    }
    CHECK_EQ_I(jim_groove_velocity(100, (jim_groove_hit){ 0, JIM_GROOVE_UNITY, 0 }), 100); /* unity: as played */
}

static void test_human(void)
{
    jim_groove g;
    jim_groove_resolve(&g, JIM_GROOVE_HUMAN, 100);
    uint32_t moved = 0, softer = 0;
    for (uint32_t t = 0; t < 96u * 64u; t += 24u) {
        const jim_groove_hit h = jim_groove_at(&g, t, 4);
        const jim_groove_hit again = jim_groove_at(&g, t, 4);
        CHECK_EQ_I(h.delay, again.delay);   /* the same every time */
        CHECK_EQ_I(h.soften, again.soften);
        CHECK(h.delay <= 6u);
        CHECK(h.soften <= 24u);
        moved += h.delay != 0u;
        softer += h.soften != 0u;
    }
    CHECK(moved > 128u); /* of 256: it wobbles */
    CHECK(softer > 128u);
    jim_groove_resolve(&g, JIM_GROOVE_SWING8, 100);
    g.human_ticks = 23; /* the most, over swing 8's 16: capped */
    for (uint32_t t = 0; t < 960u; t += 24u) {
        CHECK(jim_groove_at(&g, t, 4).delay <= JIM_GROOVE_DELAY_MAX);
    }
}

static void test_queue(void)
{
    jim_groove g;
    jim_groove_resolve(&g, JIM_GROOVE_SWING16, 100);
    jim_groove_queue q = { 0 };
    jim_groove_hit h = { 0, 0, 0 }, now = { 0, 0, 0 };
    /* tick 0: no delay, taken at once */
    CHECK(jim_groove_push(&q, &g, 0, 4, &now));
    CHECK(jim_groove_take(&q, 0, &h));
    CHECK_EQ_I(h.scale, 128);
    /* tick 24: 8 late */
    CHECK(jim_groove_push(&q, &g, 24, 4, &now));
    CHECK(!jim_groove_take(&q, 31, &h));
    CHECK(jim_groove_take(&q, 32, &h));
    CHECK_EQ_I(h.scale, 112);
    /* 1/32 steps: 24 (8 late), 36 (same sixteenth: 8 late), 48 (on time, but not before 44) */
    CHECK(jim_groove_push(&q, &g, 24, 4, &now));
    CHECK(jim_groove_push(&q, &g, 36, 4, &now));
    CHECK(jim_groove_push(&q, &g, 48, 4, &now));
    CHECK(!jim_groove_take(&q, 31, &h));
    CHECK(jim_groove_take(&q, 32, &h));
    CHECK(!jim_groove_take(&q, 43, &h));
    CHECK(jim_groove_take(&q, 44, &h));
    CHECK(jim_groove_take(&q, 48, &h)); /* the third, on time: after the second */
    CHECK(!jim_groove_take(&q, 1000, &h));
    /* full: the fifth goes at once */
    for (uint32_t i = 0; i < JIM_GROOVE_QUEUE; i++) {
        CHECK(jim_groove_push(&q, &g, 24u + i, 4, &now));
    }
    CHECK(!jim_groove_push(&q, &g, 30, 4, &now));
    CHECK_EQ_I(now.delay, 8);
    jim_groove_clear(&q);
    CHECK(!jim_groove_take(&q, 1000, &h));
}

int main(void)
{
    RUN(test_percent);
    RUN(test_place);
    RUN(test_resolve);
    RUN(test_velocity);
    RUN(test_human);
    RUN(test_queue);
    return test_summary();
}
