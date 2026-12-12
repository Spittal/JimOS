/*
 * The metronome (modules/metronome), the clock's module, in the core (support/module_host.h): installed with what its
 * module.json declares, put at the clock's place, its events delivered at a block's start, play and stop pressed as
 * an owner presses them. The core carries out what it asks of the transport service (the tempo, the meter, the
 * groove), follows the tempo in its main loop and publishes the clock before each chunk. The tempo controls, tap
 * tempo, the meter, and the click: on the beat's exact frame, the bar's first an octave up, the same audio at any
 * block size. GOLDEN_CLICK is the core's output for the script below (the click alone: nothing else is installed):
 * render and listen before changing it on purpose, and say why in the commit message.
 */
#include "jim/engines/metronome.h"
#include "jim/gfx.h"
#include "jim/manifest.h"
#include "support/module_host.h"
#include "support/test.h"

#define GOLDEN_CLICK 0x9e33bed5u

#define F(n) ((n) * 448u)
#define TURN(f, p, v) { .frame = (f), .type = JIM_EVENT_TURN, .param = (p), .value = (v) }
#define PARAM(f, p, v) { .frame = (f), .type = JIM_EVENT_PARAM, .param = (p), .value = (v) }
#define KEY(f, k) { .frame = (f), .type = JIM_EVENT_KEY, .param = (k), .velocity = 1 }

static q31 out_l[F(400)], out_r[F(400)];

typedef struct script {
    const jim_event *events;
    uint32_t count;
} script;

/* The core at its start with the metronome at the clock's place, the song at its start on the first frame; then
 * `frames` in blocks of `block` (an event's frame: a multiple of it), into out_l and out_r; the audio's hash. The
 * click's level is put at the module's own initial value exactly (16384: the core's own first send is the value the
 * page shows, 50.0, a step under it), so GOLDEN_CLICK is the audio the module's process() gives by itself. With
 * `page`, its page is shown first (the tempo key): a tap is that key pressed there, and the main loop's idle(), which
 * turns taps into a tempo, runs before each of the page's frames. */
static uint32_t run_on(const script *s, uint32_t frames, uint32_t block, int page)
{
    int16_t values[JIM_PARAM_COUNT];
    for (unsigned p = 0; p < JIM_PARAM_COUNT; p++) {
        values[p] = p == JIM_METRONOME_PARAM_LEVEL ? 16384 : -1; /* -1: its initial one */
    }
    jim_host_start();
    CHECK_EQ_I(jim_host_add(&jim_engine_metronome, JIM_MANIFEST_METRONOME), 0);
    CHECK_EQ_I(jim_host_put(&jim_engine_metronome, values), 0);
    if (page) {
        jim_host_press("tempo");
        CHECK(jim_host_ui("bar.crumbs") != 0);
    }
    jim_host_locate(0);
    uint32_t next = 0;
    for (uint32_t done = 0; done < frames;) {
        while (next < s->count && s->events[next].frame <= done) {
            const jim_event *e = &s->events[next++];
            if (e->type == JIM_EVENT_KEY) { /* the shell's: play and stop are the transport's, tempo on its page a tap */
                const char *key = e->param == JIM_MKEY_PLAY ? "play" : e->param == JIM_MKEY_STOP ? "stop" : "tempo";
                jim_host_key(key, 1);
                jim_host_key(key, 0);
            } else {
                jim_host_event(&jim_engine_metronome, e);
            }
        }
        const uint32_t until = next < s->count && s->events[next].frame < frames ? s->events[next].frame : frames;
        jim_host_run(out_l + done, out_r + done, until - done, block);
        done = until;
    }
    for (uint32_t i = 0; i < frames; i++) {
        if (out_r[i] != out_l[i]) {
            CHECK(out_r[i] == out_l[i]); /* the click: the same both sides */
            break;
        }
    }
    return test_hash_stereo(TEST_HASH_START, out_l, out_r, frames);
}

static uint32_t run(const script *s, uint32_t frames, uint32_t block)
{
    return run_on(s, frames, block, 0);
}

/* The transport once what was asked in the last blocks has landed: a request made in a block is carried out before
 * the next, the tempo is followed by the main loop after it, and a tapped tempo is idle()'s, before the page's next
 * frame. 100 ms on. */
static const jim_transport_status *landed(void)
{
    jim_host_run(0, 0, 4410, 64);
    return jim_host_transport();
}

static void test_tempo(void)
{
    static const jim_event events[] = {
        TURN(0, JIM_METRONOME_PARAM_TEMPO, 5),  /* 125 */
        TURN(64, JIM_METRONOME_PARAM_FINE, -3), /* 124.7 */
    };
    const script s = { events, 2 };
    run(&s, 128, 64);
    CHECK_EQ_I(landed()->tempo_x100, 12470);
    CHECK_EQ_I(landed()->clock.bpm_x100, 12470);
    CHECK_EQ_I(landed()->clock.beats_per_bar, 4);
    CHECK_EQ_I(landed()->clock.running, 0);
    static const jim_event far[] = { TURN(0, JIM_METRONOME_PARAM_TEMPO, 127), TURN(0, JIM_METRONOME_PARAM_TEMPO, 127) };
    const script up = { far, 2 };
    run(&up, 64, 64);
    CHECK_EQ_I(landed()->tempo_x100, 30000);
    static const jim_event low[] = { TURN(0, JIM_METRONOME_PARAM_TEMPO, -127) };
    const script down = { low, 1 };
    run(&down, 64, 64);
    CHECK_EQ_I(landed()->tempo_x100, 4000);
    static const jim_event meter[] = { PARAM(0, JIM_METRONOME_PARAM_METER, 6553) }; /* the 2nd of 6: 3/4 */
    const script m = { meter, 1 };
    run(&m, 64, 64);
    CHECK_EQ_I(landed()->clock.beats_per_bar, 3);
    CHECK_EQ_I(landed()->clock.beats_per_bar, 3);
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
    run_on(&s, 106000, 64, 1);
    CHECK_EQ_I(landed()->tempo_x100, 10000);
    const script one = { taps, 1 };
    run_on(&one, 1000, 64, 1);
    CHECK_EQ_I(landed()->tempo_x100, 12000);
    static const jim_event paused[] = { KEY(0, JIM_MKEY_MODE), KEY(100032, JIM_MKEY_MODE) }; /* over 2 s apart */
    const script p = { paused, 2 };
    run_on(&p, 100100, 64, 1);
    CHECK_EQ_I(landed()->tempo_x100, 12000);
    static const jim_event fast[] = { KEY(0, JIM_MKEY_MODE), KEY(64, JIM_MKEY_MODE) }; /* 2,067 BPM: the most, 300 */
    const script f = { fast, 2 };
    run_on(&f, 128, 64, 1);
    CHECK_EQ_I(landed()->tempo_x100, 30000);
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
    if (TEST_ON_HOST) { /* the whole core runs here: a second run is 20 s in the Blackfin simulator, a frame at a time
                         * minutes, and the golden above pins the same arithmetic there */
        CHECK_EQ_I(run(&clicks, frames, 32), h);
        CHECK_EQ_I(run(&clicks, frames, 7), h);
        CHECK_EQ_I(run(&clicks, frames, 1), h);
    }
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
    CHECK_EQ_I(landed()->groove.type, JIM_GROOVE_LAID_BACK);
    CHECK_EQ_I(landed()->groove.amount, 100);
    static const jim_event down[] = { PARAM(0, JIM_METRONOME_PARAM_GROOVE, 0) };
    const script d = { down, 1 };
    run(&d, 128, 64);
    CHECK_EQ_I(landed()->groove.amount, -100);
    static const jim_event middle[] = { PARAM(0, JIM_METRONOME_PARAM_GROOVE, 16384) };
    const script m = { middle, 1 };
    run(&m, 128, 64);
    CHECK_EQ_I(landed()->groove.amount, 0);
    static const jim_event both[] = { /* one block: the amount's ask keeps the type just asked */
        PARAM(0, JIM_METRONOME_PARAM_GROOVE_TYPE, 24575), /* the 4th of 5: accent */
        PARAM(0, JIM_METRONOME_PARAM_GROOVE, 0),
    };
    const script b = { both, 2 };
    run(&b, 128, 64);
    CHECK_EQ_I(landed()->groove.type, JIM_GROOVE_ACCENT);
    CHECK_EQ_I(landed()->groove.amount, -100);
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
    CHECK_EQ_I(first_sound(0, F(400)), 0);             /* on: play at the song's start, its first beat clicks */
    CHECK_EQ_I(first_sound(2000, F(400)), 22050);
    CHECK_EQ_I(first_sound(30000, 70000), -1);         /* pressed: off (beats at 44100 and 66150 silent) */
    CHECK_EQ_I(first_sound(70000, F(400)), 88200);     /* pressed again: on */
    CHECK(peak(88200, 1764) > peak(22050, 1764) * 3 / 2); /* the bar's first, at the level kept */
}

/* Its page (the tempo key), as the core draws it, read back through the UI kit's record (what `expect ui` sees): the
 * tempo, the meter and the click's state follow what was turned, and play. */
static int shows(const char *name, const char *want)
{
    const char *got = jim_host_ui(name);
    got = got ? got : "(none)";
    if (!jim_str_equal(got, want)) {
        test_print("     ");
        test_print(name);
        test_print(": got ");
        test_print(got);
        test_print(", wanted ");
        test_print(want);
        test_print("\n");
        return 0;
    }
    return 1;
}

static void test_page(void)
{
    const script nothing = { 0, 0 };
    run_on(&nothing, 64, 64, 1);
    CHECK(shows("metronome.bpm", "120.0"));
    CHECK(shows("metronome.meter", "4/4"));
    CHECK(shows("metronome.click", "click: play"));
    static const jim_event events[] = {
        TURN(0, JIM_METRONOME_PARAM_FINE, -15),
        PARAM(0, JIM_METRONOME_PARAM_METER, 6553),
        KEY(64, JIM_MKEY_PLAY), /* the shell's, for the play key */
    };
    const script s = { events, 3 };
    run_on(&s, 128, 64, 1);
    CHECK_EQ_I(landed()->tempo_x100, 11850);
    CHECK_EQ_I(landed()->clock.beats_per_bar, 3);
    CHECK(shows("metronome.bpm", "118.5"));
    CHECK(shows("metronome.meter", "3/4"));
    CHECK(shows("metronome.click", "click on"));
    const jim_event off = PARAM(0, JIM_METRONOME_PARAM_LEVEL, 0);
    jim_host_event(&jim_engine_metronome, &off);
    (void)landed();
    CHECK(shows("metronome.click", "click off"));
}

int main(void)
{
    RUN(test_tempo);
    RUN(test_tap);
    RUN(test_click);
    RUN(test_click_toggle);
    RUN(test_groove);
    RUN(test_page);
    return test_summary();
}
