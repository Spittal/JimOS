/*
 * jim/dsp/ring.h: the edges (back = 1 and = length, count 0 and = length, a ring of one word, reads and writes across
 * the wrap) and a sweep of random gets and puts against a model that keeps every word ever written.
 */
#include "jim/dsp/ring.h"
#include "support/test.h"

#define HISTORY 4096u

/* The model: every word written, in order; word k of the ring's past is history[written - k]. */
static int32_t history[HISTORY];
static uint32_t written;

static uint32_t seed = 12345u;
static uint32_t lcg(void)
{
    seed = seed * 1664525u + 1013904223u;
    return seed;
}

static void put(jim_ring *r, uint32_t count)
{
    int32_t in[64];
    for (uint32_t i = 0; i < count; i++) {
        in[i] = (int32_t)lcg();
        history[written + i] = in[i];
    }
    jim_ring_put(r, in, count);
    written += count;
}

/* What jim_ring_get must give for word i of a read `back` behind the head: written (back - i) writes ago if that is
 * within the ring's past, else the slot's older content (zero if never written, or the word `length` later). */
static int32_t expected(uint32_t length, uint32_t back, uint32_t i)
{
    int32_t position = (int32_t)written - (int32_t)back + (int32_t)i; /* index into history, possibly ahead */
    while (position >= (int32_t)written) {
        position -= (int32_t)length; /* at or past the head: the slot's word from one turn before */
    }
    return position < 0 ? 0 : history[position];
}

static void check_get(const jim_ring *r, uint32_t back, uint32_t count)
{
    int32_t out[64];
    jim_ring_get(r, back, out, count);
    for (uint32_t i = 0; i < count; i++) {
        CHECK_EQ_I(out[i], expected(r->length, back, i));
    }
}

static void fresh(jim_ring *r, int32_t *memory, uint32_t length)
{
    for (uint32_t i = 0; i < length; i++) {
        memory[i] = 0;
    }
    jim_ring_init(r, memory, length);
    written = 0;
}

static void test_edges(void)
{
    static int32_t memory[16];
    jim_ring r;
    fresh(&r, memory, 16);
    check_get(&r, 1, 1); /* never written: zero */
    check_get(&r, 16, 16);
    put(&r, 0);
    CHECK_EQ_I(r.head, 0);
    put(&r, 10);
    check_get(&r, 1, 1);   /* the last word */
    check_get(&r, 10, 10); /* all ten, oldest first */
    check_get(&r, 16, 16); /* six never written, then the ten */
    put(&r, 9);            /* across the wrap: head 10 -> 3 */
    CHECK_EQ_I(r.head, 3);
    check_get(&r, 16, 16); /* the read wraps too */
    check_get(&r, 5, 5);
    check_get(&r, 4, 8);   /* past the head: the oldest words */
    put(&r, 16);           /* a whole turn: head unchanged */
    CHECK_EQ_I(r.head, 3);
    check_get(&r, 16, 16);
}

static void test_one_word(void)
{
    static int32_t memory[1];
    jim_ring r;
    fresh(&r, memory, 1);
    put(&r, 1);
    CHECK_EQ_I(r.head, 0);
    check_get(&r, 1, 1);
    put(&r, 1);
    check_get(&r, 1, 1);
}

/* Random lengths, gets and puts against the model: every word of every get checked. */
static void test_sweep(void)
{
    static int32_t memory[61];
    for (uint32_t trial = 0; trial < 40; trial++) {
        uint32_t length = 1u + lcg() % 61u;
        jim_ring r;
        fresh(&r, memory, length);
        while (written + 64u <= HISTORY) {
            uint32_t back = 1u + lcg() % length;
            uint32_t most = length < 64u ? length : 64u;
            check_get(&r, back, lcg() % (most + 1u));
            put(&r, lcg() % (most + 1u));
        }
    }
}

int main(void)
{
    test_print("test_ring\n");
    RUN(test_edges);
    RUN(test_one_word);
    RUN(test_sweep);
    return test_summary();
}
