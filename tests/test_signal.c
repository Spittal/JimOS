/*
 * The core's signals (core/os/src/signal.c; ADR 0017): values, one revision, effects on change.
 */
#include "../core/os/src/signal.h"
#include "support/test.h"

static int32_t log_now[8], log_was[8];
static int logged, other_logged;

static void record(int32_t now, int32_t was)
{
    if (logged < 8) {
        log_now[logged] = now;
        log_was[logged] = was;
    }
    logged++;
}

static void record_other(int32_t now, int32_t was)
{
    (void)now;
    (void)was;
    other_logged++;
}

/* An effect that feeds another signal: the speaker off with a cable out, as the OS's. */
static void chain(int32_t now, int32_t was)
{
    (void)was;
    jim_signal_set(JIM_SIGNAL_SPEAKER, now ? 0 : 1);
}

static void test_start(void)
{
    jim_signals_init();
    CHECK_EQ_I(jim_signals_revision(), 0);
    CHECK_EQ_I(jim_signal_get(JIM_SIGNAL_JACKS), 0);
    CHECK_EQ_I(jim_signal_get(JIM_SIGNAL_BATTERY), -1);
    CHECK_EQ_I(jim_signal_get(JIM_SIGNAL_CHARGING), -1);
    CHECK_EQ_I(jim_signal_get(JIM_SIGNAL_SPEAKER), 1);
    CHECK_EQ_I(jim_signal_get(JIM_SIGNALS), 0); /* out of range: 0 */
}

/* A new value bumps the revision once; the same value again changes nothing. */
static void test_revision(void)
{
    jim_signals_init();
    jim_signal_set(JIM_SIGNAL_BATTERY, 80);
    CHECK_EQ_I(jim_signal_get(JIM_SIGNAL_BATTERY), 80);
    CHECK_EQ_I(jim_signals_revision(), 1);
    jim_signal_set(JIM_SIGNAL_BATTERY, 80);
    CHECK_EQ_I(jim_signals_revision(), 1);
    jim_signal_set(JIM_SIGNAL_CHARGING, 1);
    jim_signal_set(JIM_SIGNAL_TEMPO, 12000);
    CHECK_EQ_I(jim_signals_revision(), 3);
    jim_signal_set(JIM_SIGNALS, 5); /* out of range: nothing */
    CHECK_EQ_I(jim_signals_revision(), 3);
}

/* Effects run on a change of their signal only, with the new and old values, in the order registered. */
static void test_effects(void)
{
    jim_signals_init();
    logged = other_logged = 0;
    CHECK_EQ_I(jim_signal_effect(JIM_SIGNAL_JACKS, record), 0);
    CHECK_EQ_I(jim_signal_effect(JIM_SIGNAL_BATTERY, record_other), 0);
    jim_signal_set(JIM_SIGNAL_JACKS, 1);
    jim_signal_set(JIM_SIGNAL_JACKS, 1);
    jim_signal_set(JIM_SIGNAL_JACKS, 3);
    jim_signal_set(JIM_SIGNAL_JACKS, 0);
    CHECK_EQ_I(logged, 3);
    CHECK_EQ_I(log_now[0], 1);
    CHECK_EQ_I(log_was[0], 0);
    CHECK_EQ_I(log_now[1], 3);
    CHECK_EQ_I(log_was[1], 1);
    CHECK_EQ_I(log_now[2], 0);
    CHECK_EQ_I(log_was[2], 3);
    CHECK_EQ_I(other_logged, 0);
    CHECK_EQ_I(jim_signal_effect(JIM_SIGNALS, record), -1);
    CHECK_EQ_I(jim_signal_effect(JIM_SIGNAL_JACKS, 0), -1);
}

/* An effect may feed another signal: its change counts and runs that one's effects. */
static void test_chain(void)
{
    jim_signals_init();
    logged = 0;
    jim_signal_effect(JIM_SIGNAL_JACKS, chain);
    jim_signal_effect(JIM_SIGNAL_SPEAKER, record);
    jim_signal_set(JIM_SIGNAL_JACKS, 2);
    CHECK_EQ_I(jim_signal_get(JIM_SIGNAL_SPEAKER), 0);
    CHECK_EQ_I(jim_signals_revision(), 2);
    CHECK_EQ_I(logged, 1);
    CHECK_EQ_I(log_now[0], 0);
    CHECK_EQ_I(log_was[0], 1);
}

/* At most JIM_SIGNAL_EFFECTS; init forgets them. */
static void test_capacity(void)
{
    jim_signals_init();
    for (int i = 0; i < JIM_SIGNAL_EFFECTS; i++) {
        CHECK_EQ_I(jim_signal_effect(JIM_SIGNAL_RATE, record_other), 0);
    }
    CHECK_EQ_I(jim_signal_effect(JIM_SIGNAL_RATE, record_other), -1);
    other_logged = 0;
    jim_signal_set(JIM_SIGNAL_RATE, 65536);
    CHECK_EQ_I(other_logged, JIM_SIGNAL_EFFECTS);
    jim_signals_init();
    jim_signal_set(JIM_SIGNAL_RATE, 65536);
    CHECK_EQ_I(other_logged, JIM_SIGNAL_EFFECTS);
}

int main(void)
{
    RUN(test_start);
    RUN(test_revision);
    RUN(test_effects);
    RUN(test_chain);
    RUN(test_capacity);
    return test_summary();
}
