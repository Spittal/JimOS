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

static int gone_b(const jim_history_entry *s)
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

static unsigned dropped_count;
static uint16_t dropped_ids[8];

static void on_drop(const jim_history_entry *s)
{
    if (s->kind == JIM_HISTORY_MODULE && dropped_count < 8u) {
        dropped_ids[dropped_count] = s->before;
    }
    dropped_count++;
}

/* A module's own steps (the history service): never joined, their ids kept; the module told when one leaves, by being
 * undone then replaced, or by being the oldest past the limit. */
static void test_module_steps(void)
{
    jim_history_clear();
    dropped_count = 0;
    jim_history_on_drop(on_drop);
    turn(&mod_a, 0, 70, 71, 0); /* a turn still open */
    jim_history_module(&mod_b, 4, 0, 7, "reel", "take");
    jim_history_module(&mod_b, 4, 0, 8, "reel", "take");
    turn(&mod_a, 0, 71, 72, 10); /* within the settle time, but a module's step came between: a new step */
    CHECK_EQ_I(jim_history_count(), 4);
    CHECK_EQ_I(jim_history_at(1)->kind, JIM_HISTORY_MODULE);
    CHECK_EQ_I(jim_history_at(1)->before, 7);
    CHECK(jim_str_equal(jim_history_at(2)->name, "take"));
    jim_history_set_cursor(1); /* both takes and the turn undone */
    jim_history_module(&mod_b, 4, 0, 9, "reel", "lift");
    CHECK_EQ_I(dropped_count, 3); /* the two takes and the turn left: told */
    CHECK_EQ_I(dropped_ids[0], 7);
    CHECK_EQ_I(dropped_ids[1], 8);
    CHECK_EQ_I(jim_history_count(), 2);
    CHECK_EQ_I(jim_history_cursor(), 2);
    dropped_count = 0;
    for (unsigned i = 0; i < JIM_HISTORY_MAX; i++) {
        jim_history_module(&mod_b, 4, 0, (uint16_t)(100u + i), "reel", "take");
    }
    CHECK_EQ_I(dropped_count, 2); /* the oldest two: the turn, then lift 9 */
    CHECK_EQ_I(dropped_ids[1], 9);
    jim_history_on_drop(0);
}

/* A chain's places change (an effect put, removed, moved): the steps follow their effect; a removed one's leave. */
static void test_follow(void)
{
    jim_history_clear();
    jim_history_module(&mod_a, 0, 1, 1, "gain", "x");
    jim_history_module(&mod_a, 0, 2, 2, "gain", "x");
    jim_history_module(&mod_a, 0, 3, 3, "gain", "x");
    jim_history_module(&mod_a, 1, 2, 4, "gain", "x"); /* another unit: untouched */
    jim_history_module(&mod_a, 0, 0, 5, "tone", "x"); /* the source, place 0: untouched */
    jim_history_follow(0, 2, 0, +1); /* one put at 2 */
    CHECK_EQ_I(jim_history_at(0)->place, 1);
    CHECK_EQ_I(jim_history_at(1)->place, 3);
    CHECK_EQ_I(jim_history_at(2)->place, 4);
    CHECK_EQ_I(jim_history_at(3)->place, 2);
    CHECK_EQ_I(jim_history_at(4)->place, 0);
    jim_history_follow(0, 1, 3, 0); /* 1 and 3 swapped */
    CHECK_EQ_I(jim_history_at(0)->place, 3);
    CHECK_EQ_I(jim_history_at(1)->place, 1);
    jim_history_follow(0, 3, 0, -1); /* the one at 3 removed: its step leaves, the one at 4 comes back to 3 */
    CHECK_EQ_I(jim_history_count(), 4);
    CHECK_EQ_I(jim_history_cursor(), 4);
    CHECK_EQ_I(jim_history_at(0)->before, 2);
    CHECK_EQ_I(jim_history_at(0)->place, 1);
    CHECK_EQ_I(jim_history_at(1)->place, 3);
}

/* A module put in a place (another, or the same again): the steps made there leave, each told; the cursor stays on
 * the same steps (the owner, 2026-12-20: a multitrack or a master loaded wipes out the old one's). */
static void test_forget(void)
{
    jim_history_clear();
    jim_history_on_drop(on_drop);
    dropped_count = 0;
    jim_history_module(&mod_a, 3, 0, 1, "tape", "x");   /* the tape's place */
    jim_history_module(&mod_a, 0, 0, 2, "tone", "x");   /* the synth's: untouched */
    jim_history_module(&mod_a, 3, 0, 3, "tape", "x");
    jim_history_set_cursor(2);                          /* the last undone */
    jim_history_forget(3, 0);
    CHECK_EQ_I(jim_history_count(), 1);
    CHECK_EQ_I(jim_history_at(0)->before, 2);
    CHECK_EQ_I(jim_history_cursor(), 1);
    CHECK_EQ_I(dropped_count, 2);
    CHECK_EQ_I(dropped_ids[0], 1);
    CHECK_EQ_I(dropped_ids[1], 3);
    jim_history_on_drop(0);
}

int main(void)
{
    RUN(test_a_turn_is_one_step);
    RUN(test_oldest_dropped);
    RUN(test_undone_dropped_by_a_change);
    RUN(test_prune);
    RUN(test_module_steps);
    RUN(test_follow);
    RUN(test_forget);
    return test_summary();
}
