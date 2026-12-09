/*
 * The scope's capture (jim/dsp/scope.h, E212): each column the min and max of its frames, floored to Q15, against a
 * reference written out the plain way in 64 bits; the edges (full scale both ways, null inputs, one frame a column,
 * the ring wrapping); the same columns however the frames are split.
 */
#include "jim/dsp/scope.h"
#include "support/test.h"

static uint32_t rng = 12345u;
static q31 noise(void)
{
    rng = rng * 1664525u + 1013904223u;
    return (q31)rng;
}

/* The reference: column c of a run of frames, as the semantics say, in 64 bits. */
static void reference(const q31 *l, const q31 *r, uint32_t first, uint32_t frames, int16_t *lo, int16_t *hi)
{
    int64_t mn = INT64_MAX, mx = INT64_MIN;
    for (uint32_t f = first; f < first + frames; f++) {
        const int64_t a = l ? l[f] : 0, b = r ? r[f] : 0;
        mn = a < mn ? a : mn;
        mn = b < mn ? b : mn;
        mx = a > mx ? a : mx;
        mx = b > mx ? b : mx;
    }
    /* floor(x / 65536), whatever the platform's shift of a negative number does */
    *lo = (int16_t)(mn >= 0 ? mn / 65536 : -((-mn + 65535) / 65536));
    *hi = (int16_t)(mx >= 0 ? mx / 65536 : -((-mx + 65535) / 65536));
}

#define FRAMES 4000u
static q31 left[FRAMES], right[FRAMES];

static void check_columns(const jim_scope *s, const q31 *l, const q31 *r, uint32_t per, uint32_t columns)
{
    CHECK_EQ_I(s->head, columns);
    const uint32_t from = columns > JIM_SCOPE_COLUMNS ? columns - JIM_SCOPE_COLUMNS : 0u;
    for (uint32_t c = from; c < columns; c++) {
        int16_t lo, hi;
        reference(l, r, c * per, per, &lo, &hi);
        CHECK_EQ_I(s->lo[c & (JIM_SCOPE_COLUMNS - 1u)], lo);
        CHECK_EQ_I(s->hi[c & (JIM_SCOPE_COLUMNS - 1u)], hi);
    }
}

/* A sweep: noise at every level, several column lengths, against the reference. */
static void test_sweep(void)
{
    static const uint32_t pers[] = { 1u, 3u, 16u, 61u, 1024u };
    for (unsigned k = 0; k < sizeof pers / sizeof pers[0]; k++) {
        for (uint32_t i = 0; i < FRAMES; i++) {
            const int shift = (int)(i / 300u) % 31;
            left[i] = noise() >> shift;
            right[i] = noise() >> (30 - shift);
        }
        jim_scope s;
        jim_scope_init(&s, pers[k]);
        jim_scope_feed(&s, left, right, FRAMES);
        check_columns(&s, left, right, pers[k], FRAMES / pers[k]);
    }
}

/* The edges: full scale both ways (INT32_MIN floors to -32768, INT32_MAX to 32767), a lone sample one way, and the
 * peak. */
static void test_edges(void)
{
    jim_scope s;
    jim_scope_init(&s, 4u);
    CHECK_EQ_I(jim_scope_peak(&s), 0);
    const q31 l[8] = { INT32_MIN, 0, 0, 0, -1, -1, -1, -1 };
    const q31 r[8] = { 0, INT32_MAX, 0, 0, -65536, -65537, -1, 65535 };
    jim_scope_feed(&s, l, r, 8u);
    CHECK_EQ_I(s.head, 2);
    CHECK_EQ_I(s.lo[0], -32768);
    CHECK_EQ_I(s.hi[0], 32767);
    CHECK_EQ_I(s.lo[1], -2);    /* -65537 floors to -2 */
    CHECK_EQ_I(s.hi[1], 0);     /* 65535 floors to 0 */
    CHECK_EQ_I(jim_scope_peak(&s), 32768);
    jim_scope_init(&s, 0u); /* no frames a column: one */
    CHECK_EQ_I(s.frames, 1);
}

/* Null inputs read as silence: whole columns of 0. */
static void test_null(void)
{
    jim_scope s;
    jim_scope_init(&s, 5u);
    const q31 l[10] = { 1 << 30, 1 << 30, 1 << 30, 1 << 30, 1 << 30, -(1 << 30), 0, 0, 0, 0 };
    jim_scope_feed(&s, l, 0, 10u); /* the right null: 0 in every frame */
    CHECK_EQ_I(s.lo[0], 0);
    CHECK_EQ_I(s.hi[0], 16384);
    CHECK_EQ_I(s.lo[1], -16384);
    CHECK_EQ_I(s.hi[1], 0);
    jim_scope_feed(&s, 0, 0, 5u);
    CHECK_EQ_I(s.head, 3);
    CHECK_EQ_I(s.lo[2], 0);
    CHECK_EQ_I(s.hi[2], 0);
}

/* The same columns however the frames come: one call, or blocks of every size from 1 to 67, the ring wrapping many
 * times over. */
static void test_block_size_invariance(void)
{
    for (uint32_t i = 0; i < FRAMES; i++) {
        left[i] = noise();
        right[i] = noise() >> 3;
    }
    jim_scope whole;
    jim_scope_init(&whole, 7u);
    jim_scope_feed(&whole, left, right, FRAMES);
    check_columns(&whole, left, right, 7u, FRAMES / 7u);
    for (uint32_t block = 1; block <= 67u; block += 3u) {
        jim_scope s;
        jim_scope_init(&s, 7u);
        for (uint32_t at = 0; at < FRAMES; at += block) {
            const uint32_t n = FRAMES - at < block ? FRAMES - at : block;
            jim_scope_feed(&s, left + at, right + at, n);
        }
        CHECK_EQ_I(s.head, whole.head);
        CHECK_EQ_I(s.count, whole.count);
        for (uint32_t c = 0; c < JIM_SCOPE_COLUMNS; c++) {
            CHECK_EQ_I(s.lo[c], whole.lo[c]);
            CHECK_EQ_I(s.hi[c], whole.hi[c]);
        }
    }
}

int main(void)
{
    RUN(test_sweep);
    RUN(test_edges);
    RUN(test_null);
    RUN(test_block_size_invariance);
    return test_summary();
}
