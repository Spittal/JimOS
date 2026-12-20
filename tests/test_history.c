/*
 * The undo history (core/os/src/history.c; issue #127): steps in order, a turn one step until it settles or
 * something else is touched, the oldest dropped past the limit, what was undone dropped by a new change, and the
 * steps of a module gone pruned with the cursor kept on the same steps.
 */
#include "../core/os/src/history.h"
#include "jim/gfx.h" /* jim_str_equal */
#include "support/test.h"

static const int mod_a = 1, mod_b = 2;

static void turn(const void *m, unsigned param, uint16_t before, uint16_t after, uint32_t at)
{
    jim_history_param(m, 0, 0, param, before, after, at, "tone", "level");
}

static void test_a_turn_is_one_step(void)
{
    jim_history_clear();
    turn(&mod_a, 0, 70, 71, 1000);
    turn(&mod_a, 0, 71, 72, 1100);
    turn(&mod_a, 0, 72, 75, 1600); /* within the settle time of the last detent: the same turn */
    CHECK_EQ_I(jim_history_count(), 1);
    CHECK_EQ_I(jim_history_at(0)->before, 70);
    CHECK_EQ_I(jim_history_at(0)->after, 75);
    CHECK_EQ_I(jim_history_cursor(), 1);
    turn(&mod_a, 0, 75, 76, 1600 + JIM_HISTORY_SETTLE_MS); /* settled: a new step */
    CHECK_EQ_I(jim_history_count(), 2);
    turn(&mod_a, 1, 40, 41, 2300); /* another parameter: a new step */
    CHECK_EQ_I(jim_history_count(), 3);
    jim_history_close(); /* something else touched */
    turn(&mod_a, 1, 41, 42, 2350);
    CHECK_EQ_I(jim_history_count(), 4);
    turn(&mod_b, 1, 42, 43, 2360); /* another module's: a new step */
    CHECK_EQ_I(jim_history_count(), 5);
    CHECK(jim_str_equal(jim_history_at(0)->module_name, "tone") && jim_str_equal(jim_history_at(0)->name, "level"));
}

static void test_oldest_dropped(void)
{
    jim_history_clear();
    for (unsigned i = 0; i < JIM_HISTORY_MAX + 3u; i++) {
        jim_history_close();
        turn(&mod_a, 0, (uint16_t)i, (uint16_t)(i + 1u), i * 10u);
    }
    CHECK_EQ_I(jim_history_count(), JIM_HISTORY_MAX);
    CHECK_EQ_I(jim_history_at(0)->before, 3); /* the first three gone */
    CHECK_EQ_I(jim_history_cursor(), JIM_HISTORY_MAX);
    CHECK(jim_history_at(JIM_HISTORY_MAX) == 0);
}

static void test_undone_dropped_by_a_change(void)
{
    jim_history_clear();
    for (unsigned i = 0; i < 4u; i++) {
        jim_history_close();
        turn(&mod_a, i, 0, 1, i);
    }
    jim_history_set_cursor(2); /* two undone */
    CHECK_EQ_I(jim_history_count(), 4);
    jim_history_set_cursor(3); /* one done again */
    CHECK_EQ_I(jim_history_cursor(), 3);
    turn(&mod_a, 2, 1, 5, 100); /* the same parameter as the step at the cursor, but a new change: a new step */
    CHECK_EQ_I(jim_history_count(), 4);
    CHECK_EQ_I(jim_history_at(3)->param, 2);
    CHECK_EQ_I(jim_history_at(3)->after, 5);
    CHECK_EQ_I(jim_history_cursor(), 4);
    jim_history_set_cursor(99);
    CHECK_EQ_I(jim_history_cursor(), 4); /* kept within the steps */
}

static int gone_b(const jim_history_step *s)
{
    return s->module == &mod_b;
}

static void test_prune(void)
{
    jim_history_clear();
    const void *mods[5] = { &mod_a, &mod_b, &mod_a, &mod_b, &mod_a };
    for (unsigned i = 0; i < 5u; i++) {
        jim_history_close();
        turn(mods[i], i, 0, 1, i);
    }
    jim_history_set_cursor(3); /* a, b, a done; b, a undone */
    jim_history_prune(gone_b);
    CHECK_EQ_I(jim_history_count(), 3);
    CHECK_EQ_I(jim_history_cursor(), 2); /* still after the second a */
    CHECK_EQ_I(jim_history_at(0)->param, 0);
    CHECK_EQ_I(jim_history_at(1)->param, 2);
    CHECK_EQ_I(jim_history_at(2)->param, 4);
}

int main(void)
{
    RUN(test_a_turn_is_one_step);
    RUN(test_oldest_dropped);
    RUN(test_undone_dropped_by_a_change);
    RUN(test_prune);
    return test_summary();
}
