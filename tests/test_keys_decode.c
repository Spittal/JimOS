/* The OP-1's key map and encoder decoding (platform/op1/src/keys_decode.c, E38). */
#include "../platform/op1/src/keys_decode.h"
#include "support/test.h"

static void test_map(void)
{
    CHECK_EQ_I(jim_keys_pin_key(0, 2), JIM_KEY_SYNTH);  /* 0x23 A2 */
    CHECK_EQ_I(jim_keys_pin_key(2, 11), JIM_KEY_MIC);   /* 0x25 B3 */
    CHECK_EQ_I(jim_keys_pin_key(2, 12), JIM_KEY_USB);   /* 0x25 B4: COM */
    CHECK_EQ_I(jim_keys_pin_key(2, 7), JIM_KEY_NOTE_0); /* 0x25 A7: f3 */
    CHECK_EQ_I(jim_keys_pin_key(3, 5), JIM_KEY_NOTE_LAST); /* 0x26 A5: e5 */
    CHECK_EQ_I(jim_keys_pin_key(3, 6), JIM_KEY_NONE);
    CHECK_EQ_I(jim_keys_pin_key(4, 0), JIM_KEY_NONE);
    /* Every key but the encoder presses is on exactly one pin. */
    int seen[JIM_KEY_COUNT] = { 0 };
    for (unsigned e = 0; e < JIM_KEYS_EXPANDERS; e++) {
        for (unsigned b = 0; b < 16; b++) {
            seen[jim_keys_pin_key(e, b)]++;
        }
    }
    for (int k = JIM_KEY_NONE + 1; k < JIM_KEY_COUNT; k++) {
        CHECK_EQ_I(seen[k], k >= JIM_KEY_ENC1 && k <= JIM_KEY_ENC4 ? 0 : 1);
    }
}

static int feed(jim_quad *q, const char *states)
{
    int total = 0;
    for (; states[0] && states[1]; states += 2) {
        total += jim_quad_update(q, states[0] == '1', states[1] == '1');
        if (states[2] == ' ') {
            states++;
        }
    }
    return total;
}

static void test_quadrature(void)
{
    jim_quad q;
    jim_quad_init(&q, 0, 0);
    CHECK_EQ_I(feed(&q, "10 11"), 1);       /* clockwise: the first pin leads, one detent at 11 */
    CHECK_EQ_I(feed(&q, "01 00"), 1);       /* and the next at 00 */
    CHECK_EQ_I(feed(&q, "01 11 10 00"), -2); /* anticlockwise */
    CHECK_EQ_I(feed(&q, "10 00"), 0);       /* a wobble back to rest: nothing */
    CHECK_EQ_I(feed(&q, "10"), 0);          /* between detents: nothing yet */
    CHECK_EQ_I(feed(&q, "11"), 1);
    CHECK_EQ_I(feed(&q, "00"), 1);          /* skipped 01: two quarters in the last direction */
    jim_quad_init(&q, 1, 1);                /* starting at the other rest */
    CHECK_EQ_I(feed(&q, "01 00 10 11"), 2);
    /* A fast flick read every few milliseconds: 2, then 3, then 3 quarters a read, clockwise. Read naively the
     * threes were one quarter back each and the flick came to nothing. */
    jim_quad_init(&q, 0, 0);
    CHECK_EQ_I(feed(&q, "11 10 01 00"), 4); /* 2 quarters, 3 (11 01 00 10), 2, then 1: eight, four detents */
    CHECK_EQ_I(feed(&q, "10 11"), 1);       /* slowing again: single quarters as they are */
    CHECK_EQ_I(feed(&q, "10 11"), 0);       /* and a slow wobble back and forth is still nothing */
    jim_quad_init(&q, 0, 0);
    CHECK_EQ_I(feed(&q, "01 11 01"), -1);   /* anticlockwise, slow, then a quarter back: as read */
}

int main(void)
{
    RUN(test_map);
    RUN(test_quadrature);
    return test_summary();
}
