/*
 * The reducer (core/os/src/state.c; ADR 0012): tables of a state, an action and the state after.
 */
#include "../core/os/src/state.h"
#include "support/test.h"

static jim_action act(uint8_t type, int32_t value, uint8_t from)
{
    const jim_action a = { type, from, 0, value };
    return a;
}

/* The starting state: 120 BPM, as recorded, 4/4, stopped, the mic, not heard. */
static void test_start(void)
{
    jim_state_work w;
    jim_state_init(&w);
    CHECK_EQ_I(w.state.tempo_x100, 12000);
    CHECK_EQ_I(w.state.rate_q16, 65536);
    CHECK_EQ_I(w.state.clock.beats_per_bar, 4);
    CHECK_EQ_I(w.state.clock.running, 0);
    CHECK_EQ_I(w.state.recording, 0);
    CHECK_EQ_I(w.input.source, 0);
    CHECK_EQ_I(w.input.route, JIM_ROUTE_MIC); /* the platform's at start, until the first input module asks */
    CHECK_EQ_I(w.input.monitor, 0);
    CHECK_EQ_I(w.radio, 0);
    CHECK_EQ_I(w.locate, 0);
}

/* The owner's rule (2026-12-04, the OP-1's): the rate moves what is heard; a tempo set afterwards is a new grid and
 * the rate goes back to 1. */
static void test_tempo_and_rate(void)
{
    static const struct {
        uint8_t type;
        int32_t value;
        uint16_t tempo;
        uint32_t rate;
    } steps[] = {
        { JIM_ACTION_SET_RATE, 98304, 12000, 98304 },   /* the tape a fifth up */
        { JIM_ACTION_SET_TEMPO, 9000, 9000, 65536 },    /* a tempo: the rate back to 1 */
        { JIM_ACTION_SET_RATE, 40000, 9000, 40000 },
        { JIM_ACTION_SET_RATE, 1000, 9000, 32768 },     /* half speed at the least */
        { JIM_ACTION_SET_RATE, 900000, 9000, 131072 },  /* double at the most */
        { JIM_ACTION_SET_RATE, 0, 9000, 131072 },       /* none: nothing */
        { JIM_ACTION_SET_RATE, -65536, 9000, 131072 },  /* backwards isn't a rate: nothing */
        { JIM_ACTION_SET_TEMPO, 100, 4000, 65536 },     /* 40 BPM at the least */
        { JIM_ACTION_SET_TEMPO, 99999, 30000, 65536 },  /* 300 at the most */
    };
    jim_state_work w;
    jim_state_init(&w);
    for (unsigned i = 0; i < sizeof steps / sizeof steps[0]; i++) {
        const jim_action a = act(steps[i].type, steps[i].value, 3);
        jim_state_reduce(&w, &a);
        CHECK_EQ_I(w.state.tempo_x100, steps[i].tempo);
        CHECK_EQ_I(w.state.rate_q16, steps[i].rate);
    }
}

/* Running, armed and recording: the reducer keeps requests, not tape rules (START doesn't record; STOP ends it). */
static void test_transport(void)
{
    static const struct {
        uint8_t type;
        int32_t value;
        uint8_t running, armed, recording;
    } steps[] = {
        { JIM_ACTION_ARM, 1, 0, 1, 0 },
        { JIM_ACTION_START, 0, 1, 1, 0 },   /* armed and started: the tape says when it records */
        { JIM_ACTION_RECORD, 1, 1, 1, 1 },
        { JIM_ACTION_ARM, 0, 1, 0, 1 },     /* rec let go: recording carries on until someone says */
        { JIM_ACTION_START, 0, 1, 0, 1 },   /* again: nothing new */
        { JIM_ACTION_STOP, 0, 0, 0, 0 },    /* nothing records stopped */
        { JIM_ACTION_STOP, 0, 0, 0, 0 },    /* a second stop changes nothing: the module's own (the owner) */
        { JIM_ACTION_RECORD, 1, 0, 0, 1 },  /* rec held + a key: record now (the tape starts rolling: START) */
        { JIM_ACTION_START, 0, 1, 0, 1 },
        { JIM_ACTION_RECORD, 0, 1, 0, 0 },  /* a punch out: playing on */
    };
    jim_state_work w;
    jim_state_init(&w);
    for (unsigned i = 0; i < sizeof steps / sizeof steps[0]; i++) {
        const jim_action a = act(steps[i].type, steps[i].value, 0);
        jim_state_reduce(&w, &a);
        CHECK_EQ_I(w.state.clock.running, steps[i].running);
        CHECK_EQ_I(w.state.armed, steps[i].armed);
        CHECK_EQ_I(w.state.recording, steps[i].recording);
    }
}

static void test_meter_and_locate(void)
{
    jim_state_work w;
    jim_state_init(&w);
    jim_action a = act(JIM_ACTION_SET_METER, 7, 0);
    jim_state_reduce(&w, &a);
    CHECK_EQ_I(w.state.clock.beats_per_bar, 7);
    a = act(JIM_ACTION_SET_METER, 0, 0);
    jim_state_reduce(&w, &a);
    a = act(JIM_ACTION_SET_METER, 17, 0);
    jim_state_reduce(&w, &a);
    CHECK_EQ_I(w.state.clock.beats_per_bar, 7); /* 1-16 only */
    a = act(JIM_ACTION_LOCATE, 88200, 0);
    jim_state_reduce(&w, &a);
    CHECK_EQ_I(w.locate, 1);
    CHECK_EQ_I(w.locate_frames, 88200);
    a = act(JIM_ACTION_LOCATE, 44100, 0); /* two in a chunk: the last wins */
    jim_state_reduce(&w, &a);
    CHECK_EQ_I(w.locate_frames, 44100);
    w.locate = 0;
    a = act(JIM_ACTION_LOCATE, -1, 0);
    jim_state_reduce(&w, &a);
    CHECK_EQ_I(w.locate, 0);
}

static void test_input(void)
{
    static const struct {
        uint8_t type;
        int32_t value;
        uint8_t source, monitor;
        int16_t gain, applied;
    } steps[] = {
        { JIM_ACTION_HOST_INPUT_SOURCE, 1, 1, 0, 0, 0 },
        { JIM_ACTION_HOST_INPUT_MONITOR, 1, 1, 1, 0, 0 },
        { JIM_ACTION_HOST_INPUT_GAIN, 20, 1, 1, 20, 0 },
        { JIM_ACTION_HOST_GAIN_APPLIED, 18, 1, 1, 20, 18 },
        { JIM_ACTION_HOST_INPUT_GAIN, -100, 1, 1, -48, 18 },
        { JIM_ACTION_HOST_INPUT_GAIN, 100, 1, 1, 80, 18 },
        { JIM_ACTION_HOST_INPUT_SOURCE, 2, 2, 1, 80, 18 },       /* the inputs list's third */
        { JIM_ACTION_HOST_INPUT_SOURCE, 300, 2, 1, 80, 18 },     /* not a source: nothing */
        { JIM_ACTION_HOST_INPUT_MONITOR, 0, 2, 0, 80, 18 },
    };
    jim_state_work w;
    jim_state_init(&w);
    for (unsigned i = 0; i < sizeof steps / sizeof steps[0]; i++) {
        const jim_action a = act(steps[i].type, steps[i].value, 0);
        jim_state_reduce(&w, &a);
        CHECK_EQ_I(w.input.source, steps[i].source);
        CHECK_EQ_I(w.input.monitor, steps[i].monitor);
        CHECK_EQ_I(w.input.gain_half_db, steps[i].gain);
        CHECK_EQ_I(w.input.gain_applied, steps[i].applied);
    }
}

/* E212: the route: the platform's input the input module hears, JIM_ROUTE_* only; the source left alone. */
static void test_route(void)
{
    static const struct {
        int32_t value;
        uint8_t route;
    } steps[] = {
        { JIM_ROUTE_MIC, JIM_ROUTE_MIC },     { JIM_ROUTE_RADIO, JIM_ROUTE_RADIO }, { JIM_ROUTE_USB, JIM_ROUTE_USB },
        { JIM_ROUTES, JIM_ROUTE_USB },        /* not a route: nothing */
        { -1, JIM_ROUTE_USB },                { JIM_ROUTE_NONE, JIM_ROUTE_NONE },   { JIM_ROUTE_LINE, JIM_ROUTE_LINE },
    };
    jim_state_work w;
    jim_state_init(&w);
    jim_action a = act(JIM_ACTION_HOST_INPUT_SOURCE, 3, 0);
    jim_state_reduce(&w, &a);
    for (unsigned i = 0; i < sizeof steps / sizeof steps[0]; i++) {
        a = act(JIM_ACTION_HOST_INPUT_ROUTE, steps[i].value, 2);
        jim_state_reduce(&w, &a);
        CHECK_EQ_I(w.input.route, steps[i].route);
        CHECK_EQ_I(w.input.source, 3);
    }
}

/* E212, E243: the radio service's tune and seek are requests for the main loop, left in the work as an input's TAKE is (the
 * last one a chunk wins), the band's ends and +-1 only. What the receiver reports is the service's state, not the
 * reducer's. */
static void test_radio(void)
{
    static const struct {
        uint8_t type;
        int32_t value;
        uint8_t kept; /* the request left: its type, or 0 */
        int32_t kept_value;
    } steps[] = {
        { JIM_ACTION_HOST_RADIO_TUNE, 9370, JIM_ACTION_HOST_RADIO_TUNE, 9370 },
        { JIM_ACTION_HOST_RADIO_TUNE, 6400, JIM_ACTION_HOST_RADIO_TUNE, 6400 },   /* the band's bottom */
        { JIM_ACTION_HOST_RADIO_TUNE, 10800, JIM_ACTION_HOST_RADIO_TUNE, 10800 }, /* its top */
        { JIM_ACTION_HOST_RADIO_TUNE, 6399, 0, 0 },                          /* outside: refused */
        { JIM_ACTION_HOST_RADIO_TUNE, 10801, 0, 0 },
        { JIM_ACTION_HOST_RADIO_TUNE, -9370, 0, 0 },
        { JIM_ACTION_HOST_RADIO_SEEK, 1, JIM_ACTION_HOST_RADIO_SEEK, 1 },
        { JIM_ACTION_HOST_RADIO_SEEK, -1, JIM_ACTION_HOST_RADIO_SEEK, -1 },
        { JIM_ACTION_HOST_RADIO_SEEK, 0, 0, 0 },                             /* neither way: refused */
        { JIM_ACTION_HOST_RADIO_SEEK, 2, 0, 0 },
    };
    for (unsigned i = 0; i < sizeof steps / sizeof steps[0]; i++) {
        jim_state_work w;
        jim_state_init(&w);
        const jim_action a = act(steps[i].type, steps[i].value, 4);
        jim_state_reduce(&w, &a);
        CHECK_EQ_I(w.radio, steps[i].kept);
        CHECK_EQ_I(w.radio_value, steps[i].kept_value);
        CHECK_EQ_I(w.state.changed_by, 0); /* the radio's: not the transport's to name */
    }
    jim_state_work w;
    jim_state_init(&w);
    jim_action a = act(JIM_ACTION_HOST_RADIO_TUNE, 9030, 1);
    jim_state_reduce(&w, &a);
    a = act(JIM_ACTION_HOST_RADIO_SEEK, 1, 1); /* two in a chunk: the last wins */
    jim_state_reduce(&w, &a);
    CHECK_EQ_I(w.radio, JIM_ACTION_HOST_RADIO_SEEK);
    CHECK_EQ_I(w.radio_value, 1);
}

/* The input's TAKE: a request for the main loop (a sample's id), left in the work as LOCATE is; the state unchanged. */
static void test_take(void)
{
    jim_state_work w;
    jim_state_init(&w);
    jim_action a = act(JIM_ACTION_HOST_INPUT_TAKE, 37, 5);
    jim_state_reduce(&w, &a);
    CHECK_EQ_I(w.take, 1);
    CHECK_EQ_I(w.take_id, 37);
    CHECK_EQ_I(w.state.changed_by, 0); /* the input's: not the transport's to name */
    a = act(JIM_ACTION_HOST_INPUT_TAKE, 40, 5); /* two in a chunk: the last wins */
    jim_state_reduce(&w, &a);
    CHECK_EQ_I(w.take_id, 40);
    w.take = 0;
    a = act(JIM_ACTION_HOST_INPUT_TAKE, -1, 5); /* not an id */
    jim_state_reduce(&w, &a);
    CHECK_EQ_I(w.take, 0);
}

/* E278: a time for the real-time clock is recorded for the main loop, only if it is a time a clock may be set to
 * (jim/date.h's packed word): a real date from 2011 on, an hour under 24, minutes and seconds under 60. It changes no
 * state and names nobody. Also jim/date.h's arithmetic against known days. */
static void test_time_set(void)
{
    CHECK_EQ_I(jim_date_days(2010, 1, 1), 0);
    CHECK_EQ_I(jim_date_days(2026, 12, 2), 6179); /* E84 */
    CHECK_EQ_I(jim_date_days(2029, 6, 13), 7103); /* E82: what the unit read */
    CHECK_EQ_I(jim_date_days(2099, 9, 18), 32767);
    CHECK_EQ_I(jim_date_days(2099, 9, 19), -1);
    CHECK_EQ_I(jim_date_days(2009, 12, 31), -1);
    CHECK_EQ_I(jim_date_days(2024, 2, 29), jim_date_days(2024, 3, 1) - 1);
    CHECK_EQ_I(jim_date_days(2025, 2, 29), -1);
    CHECK_EQ_I(jim_date_days(2026, 11, 31), -1);
    for (uint32_t days = 0; days <= 32767u; days++) { /* every day the count holds, there and back, in order */
        uint16_t y;
        uint8_t m, d;
        jim_date_from_days(days, &y, &m, &d);
        CHECK_EQ_I(jim_date_days(y, m, d), (int32_t)days);
        CHECK(d >= 1 && d <= jim_date_month_days(y, m));
        CHECK_EQ_I(jim_date_packed_ok(days << 17), y >= 2011);
        CHECK_EQ_I(jim_date_pack(y, m, d, 23, 59, 59) != 0, y >= 2011);
    }
    jim_state_work w;
    jim_state_init(&w);
    jim_action a = act(JIM_ACTION_SET_TEMPO, 9000, 7);
    jim_state_reduce(&w, &a);
    const uint32_t when = jim_date_pack(2026, 12, 9, 17, 30, 5);
    CHECK_EQ_I(when, 6186u << 17 | 17u << 12 | 30u << 6 | 5u);
    a = act(JIM_ACTION_HOST_TIME_SET, (int32_t)when, 3);
    jim_state_reduce(&w, &a);
    CHECK_EQ_I(w.clock, 1);
    CHECK_EQ_I((uint32_t)w.clock_value, when);
    CHECK_EQ_I(w.state.changed_by, 7); /* not the transport's to name */
    CHECK_EQ_I(w.state.tempo_x100, 9000);
    w.clock = 0;
    const uint32_t bad[] = { 0, 364u << 17, 6186u << 17 | 24u << 12, 6186u << 17 | 60u << 6, 6186u << 17 | 60u,
                             0xFFFFFFFFu };
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        a = act(JIM_ACTION_HOST_TIME_SET, (int32_t)bad[i], 3);
        jim_state_reduce(&w, &a);
        CHECK_EQ_I(w.clock, 0);
    }
    a = act(JIM_ACTION_HOST_TIME_SET, (int32_t)(32767u << 17 | 23u << 12 | 59u << 6 | 59u), 0); /* the last second */
    jim_state_reduce(&w, &a);
    CHECK_EQ_I(w.clock, 1);
}

/* Who changed the transport last is kept; something that isn't an action changes nothing, its sender included, and
 * neither does another service's action (it was every accepted action: after the safe area was set, a module that
 * had set the tempo read "the core" and took its own tempo for someone else's). */
static void test_changed_by(void)
{
    jim_state_work w;
    jim_state_init(&w);
    jim_action a = act(JIM_ACTION_SET_RATE, 70000, 9);
    jim_state_reduce(&w, &a);
    CHECK_EQ_I(w.state.changed_by, 9);
    a = act(0, 5, 4);
    jim_state_reduce(&w, &a);
    a = act(JIM_ACTION_HOST_COUNT, 5, 4);
    jim_state_reduce(&w, &a);
    CHECK_EQ_I(w.state.changed_by, 9);
    a = act(JIM_ACTION_SET_METER, 99, 4); /* out of range: not applied, nobody named */
    jim_state_reduce(&w, &a);
    CHECK_EQ_I(w.state.changed_by, 9);
    /* accepted, and not the transport's: applied, the transport's last asker as it was */
    static const struct {
        uint8_t type;
        int32_t value;
    } others[] = {
        { JIM_ACTION_SET_SAFE_AREA, 0 },        { JIM_ACTION_HOST_INPUT_MONITOR, 1 }, { JIM_ACTION_HOST_INPUT_GAIN, 6 },
        { JIM_ACTION_HOST_RADIO_TUNE, 9030 },   { JIM_ACTION_HOST_RADIO_SEEK, 1 },    { JIM_ACTION_HOST_INPUT_TAKE, 3 },
    };
    for (unsigned i = 0; i < sizeof others / sizeof others[0]; i++) {
        a = act(others[i].type, others[i].value, (uint8_t)(i & 1u ? 4 : 0));
        jim_state_reduce(&w, &a);
        CHECK_EQ_I(w.state.changed_by, 9);
    }
    CHECK_EQ_I(w.radio, JIM_ACTION_HOST_RADIO_SEEK); /* they were applied */
    CHECK_EQ_I(w.take_id, 3);
    /* every transport action names its asker */
    static const struct {
        uint8_t type;
        int32_t value;
    } transport[] = {
        { JIM_ACTION_SET_TEMPO, 12000 }, { JIM_ACTION_SET_METER, 3 }, { JIM_ACTION_SET_RATE, 70000 },
        { JIM_ACTION_START, 0 },         { JIM_ACTION_STOP, 0 },      { JIM_ACTION_ARM, 1 },
        { JIM_ACTION_RECORD, 1 },        { JIM_ACTION_LOCATE, 0 },
    };
    for (unsigned i = 0; i < sizeof transport / sizeof transport[0]; i++) {
        a = act(transport[i].type, transport[i].value, (uint8_t)(20u + i));
        jim_state_reduce(&w, &a);
        CHECK_EQ_I(w.state.changed_by, 20u + i);
    }
    a = act(JIM_ACTION_START, 0, 0);
    jim_state_reduce(&w, &a);
    CHECK_EQ_I(w.state.changed_by, 0);
}

/* jim_transport_read (the transport service's read for the main loop): a still state copies as it is. */
static void test_read(void)
{
    jim_state_work w;
    jim_state_init(&w);
    w.state.serial = 6;
    w.state.tempo_x100 = 13300;
    const jim_transport_service service = { .state = &w.state };
    jim_transport_status copy;
    jim_transport_read(&service, &copy);
    CHECK_EQ_I(copy.tempo_x100, 13300);
    CHECK_EQ_I(copy.serial, 6);
}

/* SET_GROOVE (ADR 0014): resolved into the state; an unknown type or stray bits change nothing. */
static void test_groove(void)
{
    jim_state_work w;
    jim_state_init(&w);
    CHECK_EQ_I(w.state.groove.amount, 0);
    CHECK_EQ_I(w.state.groove.scale[1], JIM_GROOVE_UNITY);
    jim_action a = act(JIM_ACTION_SET_GROOVE, JIM_GROOVE_ACTION(JIM_GROOVE_SWING16, 100), 3);
    jim_state_reduce(&w, &a);
    CHECK_EQ_I(w.state.groove.type, JIM_GROOVE_SWING16);
    CHECK_EQ_I(w.state.groove.amount, 100);
    CHECK_EQ_I(w.state.groove.delay[1], 8);
    CHECK_EQ_I(w.state.changed_by, 3);
    a = act(JIM_ACTION_SET_GROOVE, JIM_GROOVE_ACTION(JIM_GROOVE_ACCENT, -40), 0);
    jim_state_reduce(&w, &a);
    CHECK_EQ_I(w.state.groove.type, JIM_GROOVE_ACCENT);
    CHECK_EQ_I(w.state.groove.amount, -40);
    a = act(JIM_ACTION_SET_GROOVE, JIM_GROOVE_ACTION(JIM_GROOVE_TYPES, 50), 5); /* unknown: nothing */
    jim_state_reduce(&w, &a);
    CHECK_EQ_I(w.state.groove.type, JIM_GROOVE_ACCENT);
    CHECK_EQ_I(w.state.changed_by, 0);
    a = act(JIM_ACTION_SET_GROOVE, 0x10000 | JIM_GROOVE_ACTION(0, 50), 5);
    jim_state_reduce(&w, &a);
    CHECK_EQ_I(w.state.groove.amount, -40);
}

int main(void)
{
    RUN(test_start);
    RUN(test_groove);
    RUN(test_tempo_and_rate);
    RUN(test_transport);
    RUN(test_meter_and_locate);
    RUN(test_input);
    RUN(test_route);
    RUN(test_radio);
    RUN(test_take);
    RUN(test_time_set);
    RUN(test_changed_by);
    RUN(test_read);
    return test_summary();
}
