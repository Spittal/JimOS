/*
 * The metronome (engines/metronome), the clock slot's module, with the core's counter and state as the host runs
 * them (ABI 7, ADR 0012): its actions reduced, the state's tempo followed by the main loop between blocks
 * (jim_clock_follow), the clock published into the state before each block; play and stop posted as the shell does. The
 * tempo controls, tap tempo, the meter, and the click: on the beat's exact frame, the bar's first an octave up, the
 * same audio at any block size. GOLDEN_CLICK is the click's audio for the script below: render and listen before
 * changing it on purpose, and say why in the commit message.
 */
#include "../core/os/src/clock.h"
#include "jim/engines/metronome.h"
#include "support/state_host.h"
#include "support/test.h"

#define GOLDEN_CLICK 0x9e33bed5u

#define F(n) ((n) * 448u)
#define TURN(f, p, v) { .frame = (f), .type = JIM_EVENT_TURN, .param = (p), .value = (v) }
#define PARAM(f, p, v) { .frame = (f), .type = JIM_EVENT_PARAM, .param = (p), .value = (v) }
#define KEY(f, k) { .frame = (f), .type = JIM_EVENT_KEY, .param = (k), .velocity = 1 }

static uint64_t state[256];
static jim_clock_counter counter;
static q31 out_l[F(400)], out_r[64];

typedef struct script {
    const jim_event *events;
    uint32_t count;
} script;

/* Runs it for `frames` in blocks of `block`, the left channel into out_l; its audio's hash. */
static uint32_t run(const script *s, uint32_t frames, uint32_t block)
{
    for (unsigned i = 0; i < sizeof state / sizeof state[0]; i++) {
        state[i] = 0;
    }
    jim_clock_init(&counter, 12000, 4);
    host_reset(0, 12000, 4);
    host_state.transport.clock = *jim_clock_public(&counter);
    const jim_module_config config = { .max_frames = 64, .state = &host_state, .post = host_post };
    jim_engine_metronome.init(state, &config);
    uint32_t hash = TEST_HASH_START, next = 0;
    for (uint32_t done = 0; done < frames;) {
        while (next < s->count && s->events[next].frame <= done) {
            const jim_event *e = &s->events[next++];
            if (e->type == JIM_EVENT_KEY && (e->param == JIM_MKEY_PLAY || e->param == JIM_MKEY_STOP)) {
                const jim_action a = { e->param == JIM_MKEY_PLAY ? JIM_ACTION_START : JIM_ACTION_STOP, 0, 0, 0 };
                host_post(0, &a); /* the shell's: play and stop are the transport's */
            } else {
                jim_engine_metronome.handle_event(state, e);
            }
        }
        jim_engine_metronome.idle(state); /* the main loop: a tapped tempo */
        jim_clock_follow(&counter, host_state.transport.tempo_x100, host_state.transport.rate_q16);
        const uint32_t n = frames - done < block ? frames - done : block;
        counter.beats_per_bar = host_state.transport.clock.beats_per_bar;
        counter.running = host_state.transport.clock.running;
        host_state.transport.clock = *jim_clock_publish(&counter);
        jim_engine_metronome.process(state, 0, 0, out_l + done, out_r, n);
        for (uint32_t i = 0; i < n; i++) {
            CHECK(out_r[i] == out_l[done + i]);
        }
        hash = test_hash_stereo(hash, out_l + done, out_r, n);
        jim_clock_advance(&counter, n);
        done += n;
    }
    return hash;
}

static void test_tempo(void)
{
    static const jim_event events[] = {
        TURN(0, JIM_METRONOME_PARAM_TEMPO, 5),  /* 125 */
        TURN(64, JIM_METRONOME_PARAM_FINE, -3), /* 124.7 */
    };
    const script s = { events, 2 };
    run(&s, 128, 64);
    CHECK_EQ_I(host_state.transport.tempo_x100, 12470);
    CHECK_EQ_I(jim_clock_public(&counter)->bpm_x100, 12470);
    CHECK_EQ_I(host_state.transport.clock.beats_per_bar, 4);
    CHECK_EQ_I(host_state.transport.clock.running, 0);
    static const jim_event far[] = { TURN(0, JIM_METRONOME_PARAM_TEMPO, 127), TURN(0, JIM_METRONOME_PARAM_TEMPO, 127) };
    const script up = { far, 2 };
    run(&up, 64, 64);
    CHECK_EQ_I(host_state.transport.tempo_x100, 30000);
    static const jim_event low[] = { TURN(0, JIM_METRONOME_PARAM_TEMPO, -127) };
    const script down = { low, 1 };
    run(&down, 64, 64);
    CHECK_EQ_I(host_state.transport.tempo_x100, 4000);
    static const jim_event meter[] = { PARAM(0, JIM_METRONOME_PARAM_METER, 6553) }; /* the 2nd of 6: 3/4 */
    const script m = { meter, 1 };
    run(&m, 64, 64);
    CHECK_EQ_I(host_state.transport.clock.beats_per_bar, 3);
    CHECK_EQ_I(jim_clock_public(&counter)->beats_per_bar, 3);
}

/* Taps a beat at 100 BPM apart (26,460 frames, rounded to the block): 100 BPM; one tap alone, or after a pause,
 * changes nothing. */
static void test_tap(void)
{
    static const jim_event taps[] = {
        KEY(0, JIM_MKEY_MODE), KEY(26432, JIM_MKEY_MODE), KEY(52928, JIM_MKEY_MODE), KEY(79424, JIM_MKEY_MODE),
        KEY(105856, JIM_MKEY_MODE),
    };
    const script s = { taps, 5 };
    run(&s, 106000, 64);
    CHECK_EQ_I(host_state.transport.tempo_x100, 10000);
    const script one = { taps, 1 };
    run(&one, 1000, 64);
    CHECK_EQ_I(host_state.transport.tempo_x100, 12000);
    static const jim_event paused[] = { KEY(0, JIM_MKEY_MODE), KEY(100032, JIM_MKEY_MODE) }; /* over 2 s apart */
    const script p = { paused, 2 };
    run(&p, 100100, 64);
    CHECK_EQ_I(host_state.transport.tempo_x100, 12000);
    static const jim_event fast[] = { KEY(0, JIM_MKEY_MODE), KEY(64, JIM_MKEY_MODE) }; /* 2,067 BPM: the most, 300 */
    const script f = { fast, 2 };
    run(&f, 128, 64);
    CHECK_EQ_I(host_state.transport.tempo_x100, 30000);
}

/* The click: play starts it, every beat at 120 BPM (22,050 frames), the bar's first (88,200) an octave up and louder;
 * stop and orange (the click's level) all the way down silence it. */
static const jim_event click_events[] = {
    KEY(F(10), JIM_MKEY_PLAY),
    PARAM(F(300), JIM_METRONOME_PARAM_LEVEL, 0),
    PARAM(F(320), JIM_METRONOME_PARAM_LEVEL, 32767),
    KEY(F(380), JIM_MKEY_STOP),
};
static const script clicks = { click_events, 4 };

static int32_t first_sound(uint32_t from, uint32_t to)
{
    for (uint32_t i = from; i < to; i++) {
        if (out_l[i]) {
            return (int32_t)i;
        }
    }
    return -1;
}

static q31 peak(uint32_t from, uint32_t n)
{
    q31 p = 0;
    for (uint32_t i = from; i < from + n; i++) {
        p = out_l[i] > p ? out_l[i] : out_l[i] < -p ? -out_l[i] : p;
    }
    return p;
}

static void test_click(void)
{
    const uint32_t frames = F(400);
    const uint32_t h = run(&clicks, frames, 64);
    CHECK_EQ_I(first_sound(0, frames), 22050); /* the first beat after play */
    CHECK_EQ_I(first_sound(22051 + 2000, frames), 44100);
    CHECK_EQ_I(first_sound(44100 + 2000, frames), 66150);
    CHECK_EQ_I(first_sound(66150 + 2000, frames), 88200);
    CHECK(peak(88200, 1764) > peak(66150, 1764) * 3 / 2); /* the bar's first: louder */
    CHECK_EQ_I(first_sound(F(300), F(320)), -1);          /* orange down: off */
    CHECK(first_sound(F(320), F(380)) > 0);
    CHECK_EQ_I(first_sound(F(380) + 1800, frames), -1);   /* stopped */
    CHECK_EQ_I(h, GOLDEN_CLICK);
    CHECK_EQ_I(run(&clicks, frames, 7), h);
    CHECK_EQ_I(run(&clicks, frames, 1), h);
    CHECK_EQ_I(run(&clicks, frames, 32), h);
}

/* Orange and shift + orange ask the core for the song's groove (ADR 0014): the middle none, the ends -100 and 100. */
static void test_groove(void)
{
    static const jim_event events[] = {
        PARAM(0, JIM_METRONOME_PARAM_GROOVE_TYPE, 16383), /* the 3rd of 5: laid back */
        PARAM(64, JIM_METRONOME_PARAM_GROOVE, 32767),
    };
    const script s = { events, 2 };
    run(&s, 256, 64);
    CHECK_EQ_I(host_state.groove.type, JIM_GROOVE_LAID_BACK);
    CHECK_EQ_I(host_state.groove.amount, 100);
    static const jim_event down[] = { PARAM(0, JIM_METRONOME_PARAM_GROOVE, 0) };
    const script d = { down, 1 };
    run(&d, 128, 64);
    CHECK_EQ_I(host_state.groove.amount, -100);
    static const jim_event middle[] = { PARAM(0, JIM_METRONOME_PARAM_GROOVE, 16384) };
    const script m = { middle, 1 };
    run(&m, 128, 64);
    CHECK_EQ_I(host_state.groove.amount, 0);
    static const jim_event both[] = { /* one block: the amount's ask keeps the type just asked */
        PARAM(0, JIM_METRONOME_PARAM_GROOVE_TYPE, 24575), /* the 4th of 5: accent */
        PARAM(0, JIM_METRONOME_PARAM_GROOVE, 0),
    };
    const script b = { both, 2 };
    run(&b, 128, 64);
    CHECK_EQ_I(host_state.groove.type, JIM_GROOVE_ACCENT);
    CHECK_EQ_I(host_state.groove.amount, -100);
}

/* Orange pressed turns the click off and, pressed again, on at the level it had (the owner, 2026-12-07). */
#define TAP(f, t) { .frame = (f), .type = JIM_EVENT_TAP, .param = (t) }
static void test_click_toggle(void)
{
    static const jim_event events[] = {
        KEY(0, JIM_MKEY_PLAY), TAP(30000, JIM_METRONOME_TAP_CLICK), TAP(70000, JIM_METRONOME_TAP_CLICK),
    };
    const script s = { events, 3 };
    run(&s, F(400), 64);
    CHECK_EQ_I(first_sound(0, F(400)), 22050);         /* on */
    CHECK_EQ_I(first_sound(30000, 70000), -1);         /* pressed: off (beats at 44100 and 66150 silent) */
    CHECK_EQ_I(first_sound(70000, F(400)), 88200);     /* pressed again: on */
    CHECK(peak(88200, 1764) > peak(22050, 1764) * 3 / 2); /* the bar's first, at the level kept */
}

int main(void)
{
    RUN(test_tempo);
    RUN(test_tap);
    RUN(test_click);
    RUN(test_click_toggle);
    RUN(test_groove);
    return test_summary();
}
