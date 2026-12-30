/*
 * The tape module (issue #48) through its module ABI: what is recorded is what plays back, forwards and
 * reversed; overdub adds; the takes' edits (lift, drop, split, join, slide, erase) and the loop. The state is read
 * through what the tape's screen records (jim/ui.h), as the simulator's sessions do. The test calls the tape itself;
 * where a case gives it a transport, it is the module host's transport alone (support/module_host.h): what the tape
 * asks is carried out as the core carries it out, and counted.
 */
#include "jim/dsp/osc_sine.h"
#include "jim/engines/tape.h"
#include "jim/ui.h"
#include "support/module_host.h"
#include "support/test.h"

#define POOL (4u * 44100u) /* four seconds of pool */
#define BLOCK 32u

static uint64_t state[JIM_TAPE_STATE_BYTES / 8u];
static int16_t pool[POOL];
static jim_tracks_status lent; /* the tracks service's state (E285): `lent` 0 but where a test lends the tracks */
/* E353: the stereo pairs the tape asks for, kept where the core keeps them */
static int t_link(const jim_tracks_service *t, uint32_t stereo)
{
    (void)t;
    lent.stereo = (uint8_t)stereo;
    return 0;
}
static const jim_tracks_service lent_service = { .state = &lent, .link = t_link }; /* no song: as long as its memory */
static q31 in_l[BLOCK], in_r[BLOCK], out_l[BLOCK], out_r[BLOCK];
static jim_rgb565 pixels[320 * 160];
static int32_t ramp; /* the input: a rising count, so order and direction show in what is recorded */
static int stereo_in; /* E353: the right the left's negative, so a pair's two sides can't be mistaken */

/* The input's two sides for ramp value v. */
static void input(uint32_t i, int32_t v)
{
    in_l[i] = (q31)(v & 0x3FFF) << 16;
    in_r[i] = stereo_in ? (q31)((uint32_t)-(v & 0x3FFF) << 16) : in_l[i];
}

static const jim_clock *use_clock; /* the next start() gives the core's state with this clock, or none */
static const jim_storage_service *use_store; /* issue #78: the next start() gives the tape this folder, or none */
/* Issue #127: the history service, as the core's (main loop only), its steps recorded; the next start() gives it */
static int use_history;
static struct {
    unsigned made, wiped;
    uint32_t id[16];
    char name[16][16];
} steps;
static int h_step(const jim_history_service *h, uint32_t id, const char *name)
{
    (void)h;
    if (steps.made < 16u) {
        steps.id[steps.made] = id;
        jim_str_copy(steps.name[steps.made], sizeof steps.name[0], name);
    }
    steps.made++;
    return 0;
}
static int h_wipe(const jim_history_service *h)
{
    (void)h;
    steps.wiped++;
    return 0;
}
static const jim_history_service h_service = { h_step, h_wipe };
/* 480 BPM: a 4/4 bar is 22050 frames (0.5 s), so loops snapped to bars fit the four seconds of pool */
static const jim_clock fast_clock = { 0, 0, 15052800u / 4u, 48000, 4, 0 };

/* The transport's state (a case that gave start() a clock), and the frame the tape last asked the clock moved to: -1,
 * none since the start or the last forgotten(). */
#define song (jim_host_transport_alone_state())

static int32_t located(void)
{
    int32_t frames = -1;
    (void)jim_host_asked(JIM_HOST_ASK_LOCATE, &frames);
    return frames;
}

static void forgotten(void)
{
    jim_host_asked_forget();
}

static void start(void)
{
    for (unsigned i = 0; i < sizeof state / sizeof state[0]; i++) {
        state[i] = 0;
    }
    for (unsigned i = 0; i < POOL; i++) {
        pool[i] = 0;
    }
    lent.count = JIM_TAPE_TRACKS;
    lent.stereo = 0;
    lent.lent = 0; /* no mixer: the tape sums its tracks */
    const jim_module_config config = { .max_frames = BLOCK, .bulk = pool, .bulk_bytes = sizeof pool,
                                       .transport = use_clock ? jim_host_transport_alone(use_clock) : 0, .tracks = &lent_service,
                                       .storage = use_store, .history = use_history ? &h_service : 0 };
    steps.made = steps.wiped = 0;
    jim_engine_tape.init(state, &config);
    jim_ui_set_safe((jim_rect){ 0, 0, 320, 160 });
    const jim_event full = { 0, JIM_EVENT_PARAM, 0, 0, 3, Q15_MAX }; /* record level: all of it */
    jim_engine_tape.handle_event(state, &full);
    ramp = 1;
    stereo_in = 0;
}

static void send(jim_event_type type, uint8_t param, int down, int shift, q15 value)
{
    const jim_event e = { 0, type, (uint8_t)shift, (uint8_t)down, param, value };
    jim_engine_tape.handle_event(state, &e);
}

static void press(jim_module_key k, int shift)
{
    send(JIM_EVENT_KEY, (uint8_t)k, 1, shift, 0);
    send(JIM_EVENT_KEY, (uint8_t)k, 0, shift, 0);
}

/* Runs `frames` frames with the ramp as input (or silence); keeps the last output sample. */
static q31 run(uint32_t frames, int input_on)
{
    q31 last = 0;
    while (frames) {
        const uint32_t n = frames < BLOCK ? frames : BLOCK;
        for (uint32_t i = 0; i < n; i++) {
            input(i, input_on ? ramp++ : 0);
        }
        jim_engine_tape.process(state, in_l, in_r, out_l, out_r, n);
        last = out_l[n - 1u];
        frames -= n;
    }
    return last;
}

static const char *note(const char *name)
{
    const jim_canvas c = { pixels, 320, 160, 320, 0, 0, 0 };
    jim_ui_begin();
    jim_engine_tape.draw(state, &c);
    const jim_ui_item *item = jim_ui_find(name);
    return item ? item->value : "";
}

static int note_is(const char *name, const char *want)
{
    const char *got = note(name);
    if (!jim_str_equal(got, want)) {
        test_print("    ");
        test_print(name);
        test_print(": ");
        test_print(got);
        test_print(" (wanted ");
        test_print(want);
        test_print(")\n");
        return 0;
    }
    return 1;
}

/* Record + play for `frames`, then stop. */
static void record(uint32_t frames)
{
    send(JIM_EVENT_KEY, JIM_MKEY_REC, 1, 0, 0);
    press(JIM_MKEY_PLAY, 0);
    send(JIM_EVENT_KEY, JIM_MKEY_REC, 0, 0, 0);
    run(frames, 1);
    press(JIM_MKEY_STOP, 0);
}

static void to_start(void)
{
    send(JIM_EVENT_KEY, JIM_MKEY_STOP, 1, 0, 0);
    press(JIM_MKEY_LEFT, 0);
    send(JIM_EVENT_KEY, JIM_MKEY_STOP, 0, 0, 0);
}

/* Plays from the start and checks every frame's output equals what `expect` says for it. */
static int plays_back(uint32_t frames, int32_t (*expect)(uint32_t))
{
    to_start();
    press(JIM_MKEY_PLAY, 0);
    int bad = 0;
    for (uint32_t done = 0; done < frames;) {
        const uint32_t n = frames - done < BLOCK ? frames - done : BLOCK;
        for (uint32_t i = 0; i < n; i++) {
            in_l[i] = in_r[i] = 0;
        }
        jim_engine_tape.process(state, in_l, in_r, out_l, out_r, n);
        for (uint32_t i = 0; i < n; i++) {
            const int32_t got = out_l[i] >> 16, want = expect(done + i);
            if (got != want && bad++ < 3) {
                test_print("    frame ");
                test_print_int(done + i);
                test_print(": ");
                test_print_int(got);
                test_print(" (wanted ");
                test_print_int(want);
                test_print(")\n");
            }
        }
        done += n;
    }
    press(JIM_MKEY_STOP, 0);
    return bad == 0;
}

/* E191: input x, the i-th of a recording `len` samples long, over silence: faded in over the first 128 samples
 * written and out over the last 128, as the tape does (x k / 128, k counted from either end). */
static int32_t faded(int32_t x, uint32_t i, uint32_t len)
{
    if (i < 128u) {
        x = (x * (int32_t)i) >> 7;
    }
    if (len - 1u - i < 128u) {
        x = (x * (int32_t)(len - 1u - i)) >> 7;
    }
    return x;
}

static int32_t forwards(uint32_t frame)
{
    return frame < 1000u ? faded((int32_t)(frame + 1u), frame, 1000u) : 0;
}

static int32_t forwards_4000(uint32_t frame)
{
    return frame < 4000u ? faded((int32_t)(frame + 1u), frame, 4000u) : 0;
}

static int32_t forwards_long(uint32_t frame)
{
    return frame < 44100u ? faded((int32_t)((frame + 1u) & 0x3FFFu), frame, 44100u) : 0;
}

static void test_records_and_plays_back(void)
{
    start();
    record(1000);
    CHECK(note_is("tape.takes", "1"));
    CHECK(plays_back(1200, forwards));
}

static int32_t backwards(uint32_t frame)
{
    /* recorded with the tape running backwards from 1000 down to 1: the first sample written (1) is at 1000 */
    return frame >= 1u && frame <= 1000u ? faded((int32_t)(1001u - frame), 1000u - frame, 1000u) : 0;
}

static void test_reverse_recording_plays_reversed(void)
{
    start();
    run(0, 0);
    /* the head to 1000: play forwards for 1000 frames, stop */
    press(JIM_MKEY_PLAY, 0);
    run(1000, 0);
    press(JIM_MKEY_STOP, 0);
    press(JIM_MKEY_PLAY, 1); /* shift + play: reverse, rolling */
    record(1000);
    CHECK(note_is("tape.dir", "reverse"));
    press(JIM_MKEY_PLAY, 1); /* forwards again */
    press(JIM_MKEY_STOP, 0);
    CHECK(plays_back(1100, backwards));
}

static int32_t doubled(uint32_t frame)
{
    if (frame >= 1000u) {
        return 0;
    }
    return faded((int32_t)(frame + 1u), frame, 1000u) + faded((int32_t)(frame + 1001u), frame, 1000u);
}

static void test_overdub_adds(void)
{
    start();
    record(1000);
    to_start();
    record(1000); /* the ramp goes on: 1001..2000 over 1..1000 */
    CHECK(note_is("tape.takes", "1"));
    CHECK(plays_back(1100, doubled));
}

/* Blue is a weighted flywheel: a fast spin (20 detents in 160 ms) carries a stopped tape about 3 s, slowing as it
 * goes, and it comes to rest by itself. */
static void test_scrub_flywheel(void)
{
    start();
    for (int i = 0; i < 20; i++) {
        send(JIM_EVENT_TURN, 0, 0, 0, 1);
        run(JIM_SAMPLE_RATE / 125u, 0); /* 8 ms */
    }
    run(JIM_SAMPLE_RATE / 2u, 0);
    const char *t = note("tape.time"); /* m:ss.t: tenths below */
    const int early = ((t[2] - '0') * 10 + (t[3] - '0')) * 10 + (t[5] - '0');
    run(JIM_SAMPLE_RATE / 2u, 0);
    t = note("tape.time");
    const int mid = ((t[2] - '0') * 10 + (t[3] - '0')) * 10 + (t[5] - '0');
    run(JIM_SAMPLE_RATE * 3u, 0);
    t = note("tape.time");
    const int rest = ((t[2] - '0') * 10 + (t[3] - '0')) * 10 + (t[5] - '0');
    run(JIM_SAMPLE_RATE / 2u, 0);
    CHECK(note_is("tape.time", t)); /* at rest */
    CHECK(rest >= 25 && rest <= 36); /* about 3 s */
    CHECK(mid - early < early && rest - mid < mid - early); /* it slows: each stretch moves less than the last */
}

/* The speed in semitones (the owner, 2026-12-03): white an octave either way a semitone a detent, shift + white the
 * intervals; the tape moves at 2^(st / 12). */
static void test_speed_semitones(void)
{
    start();
    CHECK(note_is("tape.speed", "0 st"));
    send(JIM_EVENT_TURN, 2, 0, 0, 20); /* white: an octave up at most, twice the speed (the tape keeps it) */
    CHECK(note_is("tape.speed", "+12 st"));
    press(JIM_MKEY_PLAY, 0);
    run(44100, 0);
    CHECK(note_is("tape.time", "0:02.0"));
    send(JIM_EVENT_TURN, 2, 0, 0, -5); /* +7, a fifth, x1.498 */
    CHECK(note_is("tape.speed", "+7 st"));
    run(44100, 0);
    CHECK(note_is("tape.time", "0:03.4"));
    send(JIM_EVENT_TURN, 6, 0, 0, -1); /* shift + white: the next interval down, a fourth */
    CHECK(note_is("tape.speed", "+5 st"));
    send(JIM_EVENT_TURN, 6, 0, 0, -3); /* 0, then -5, then a fifth down */
    CHECK(note_is("tape.speed", "-7 st"));
    run(44100, 0);
    CHECK(note_is("tape.time", "0:04.1")); /* x0.667: 4.16 s */
    send(JIM_EVENT_TURN, 2, 0, 0, -30);
    CHECK(note_is("tape.speed", "-12 st"));
    send(JIM_EVENT_TURN, 6, 0, 0, -1); /* none lower */
    CHECK(note_is("tape.speed", "-12 st"));
}

/* The record level shown by the meter, in dB (the owner, 2026-12-03). */
static void test_gain_shown(void)
{
    start();
    CHECK(note_is("tape.gain", "0"));
    CHECK(note_is("tape.gain_shown", "no")); /* start() sent it as it was: nothing to show */
    send(JIM_EVENT_PARAM, 3, 0, 0, 16384);
    CHECK(note_is("tape.gain_shown", "yes"));
    CHECK(note_is("tape.gain", "-6"));
    send(JIM_EVENT_PARAM, 3, 0, 0, 1024);
    CHECK(note_is("tape.gain", "-30"));
    send(JIM_EVENT_PARAM, 3, 0, 0, 1);
    CHECK(note_is("tape.gain", "-90"));
    send(JIM_EVENT_PARAM, 3, 0, 0, 0);
    CHECK(note_is("tape.gain", "off"));
}

/* Rec arm: the tape moved by hand, forwards, then back past where it started. */
static void test_rec_arm_by_hand(void)
{
    start();
    press(JIM_MKEY_PLAY, 0);
    run(44100, 0); /* the head at 1 s */
    press(JIM_MKEY_STOP, 0);
    send(JIM_EVENT_KEY, JIM_MKEY_REC, 1, 1, 0); /* shift + record: armed */
    send(JIM_EVENT_KEY, JIM_MKEY_REC, 0, 1, 0);
    CHECK(note_is("tape.transport", "arm"));
    send(JIM_EVENT_TURN, 0, 0, 0, 3); /* a flick forwards: the flywheel carries the tape on */
    run(44100, 1);
    send(JIM_EVENT_TURN, 0, 0, 0, -6); /* and back */
    run(88200, 1);
    press(JIM_MKEY_STOP, 0);
    CHECK(note_is("tape.takes", "1"));
    CHECK(note("tape.take")[0] != 'n'); /* the head is on what it recorded last */
}

static void test_edits(void)
{
    start();
    record(44100); /* 0:00.0-0:01.0 */
    to_start();
    send(JIM_EVENT_TURN, 0, 0, 0, 1);
    press(JIM_MKEY_PLAY, 0);
    run(22050 - 8, 0);
    press(JIM_MKEY_STOP, 0);
    run(2000, 0); /* the push dies away */
    press(JIM_MKEY_SPLIT, 0);
    CHECK(note_is("tape.takes", "2"));
    CHECK(note_is("tape.take", "0:00.5-0:01.0"));
    press(JIM_MKEY_LIFT, 0);
    CHECK(note_is("tape.takes", "1"));
    CHECK(note_is("tape.clip", "1"));
    CHECK(note_is("tape.take", "0:00.0-0:00.5")); /* the take before the hole: it ends at the head */
    press(JIM_MKEY_DROP, 0); /* back where it was; the tape moves to its end */
    CHECK(note_is("tape.takes", "2"));
    CHECK(note_is("tape.time", "0:01.0"));
    to_start();
    press(JIM_MKEY_SPLIT, 1); /* shift + split: joined with the nearest */
    CHECK(note_is("tape.takes", "1"));
    CHECK(note_is("tape.take", "0:00.0-0:01.0"));
    send(JIM_EVENT_TURN, 4, 0, 0, 10); /* shift + blue: the take slides */
    CHECK(note_is("tape.take", "none")); /* it left the head behind */
    send(JIM_EVENT_SHOWN, 0, 0, 0, 1);
    press(JIM_MKEY_STOP, 1); /* shift + stop: the OS's undo (issue #127), nothing of the tape's */
    press(JIM_MKEY_T1, 0);
    CHECK(note_is("tape.say", "none"));
    CHECK(note_is("tape.takes", "1"));
}

/* Issue #80: the pool's room under erased sound is recorded into again. The memory holds two chunks (about 3 s): 2 s
 * recorded, erased, and 2 s more fit only if the pool's top came back down. */
static uint32_t reclaim_first; /* the ramp's value the take checked begins with */
static int32_t from_ramp(uint32_t frame)
{
    return frame < 2u * 44100u ? faded((int32_t)((reclaim_first + frame) & 0x3FFFu), frame, 2u * 44100u) : 0;
}

static void idle_passes(void) /* main-loop passes, the audio path between them, the tape stopped */
{
    for (int i = 0; i < 4; i++) {
        jim_engine_tape.background(state);
        run(BLOCK, 0);
    }
}

/* Settings, "erase tape" pressed twice: the whole tape (issue #127) */
static void erase_tape(void)
{
    send(JIM_EVENT_SETTING_PRESS, 3, 0, 0, 0);
    send(JIM_EVENT_SETTING_PRESS, 3, 0, 0, 0);
}

/* Issue #127: the core undoes (`back`) or does again the step `id` */
static void undo_step(uint32_t id, int back)
{
    const jim_event e = { 0, JIM_EVENT_UNDO, 0, (uint8_t)back, 0, (q15)(uint16_t)id };
    jim_engine_tape.handle_event(state, &e);
}

static int step_is(unsigned n, const char *name)
{
    if (steps.made <= n || !jim_str_equal(steps.name[n], name)) {
        test_print("    step ");
        test_print_int((int32_t)n);
        test_print(": ");
        test_print(steps.made > n ? steps.name[n] : "(none)");
        test_print(" (wanted ");
        test_print(name);
        test_print(")\n");
        return 0;
    }
    return 1;
}

static void test_erased_room_recorded_again(void)
{
    start();
    record(2u * 44100u);
    erase_tape();
    CHECK(note_is("tape.takes", "0"));
    idle_passes();
    to_start();
    reclaim_first = (uint32_t)ramp;
    record(2u * 44100u);
    CHECK(note_is("tape.say", "none"));
    CHECK(plays_back(2u * 44100u + 100u, from_ramp));
}

/* Only what nothing uses: track 1's second of sound, lifted, stays in the clipboard; track 2's, erased, is room again.
 * The pool's top comes down to the chunk's edge past the clipboard's sound, not below it: recorded again, track 2's
 * new take goes from there, not over it; dropped back, track 1's plays as recorded. */
static void test_reclaim_keeps_what_is_used(void)
{
    start();
    record(44100); /* track 1: pool 0 to 44,100 */
    press(JIM_MKEY_T2, 0);
    to_start();
    record(44100); /* track 2: pool 44,100 to 88,200 */
    press(JIM_MKEY_T1, 0);
    to_start();
    press(JIM_MKEY_LIFT, 0); /* track 1's take into the clipboard */
    erase_tape();
    idle_passes();
    press(JIM_MKEY_DROP, 0); /* back on track 1 */
    press(JIM_MKEY_T2, 0);
    to_start();
    record(44100); /* from 65,536: into the second chunk, not over track 1 */
    CHECK(note_is("tape.say", "none"));
    to_start();
    press(JIM_MKEY_LIFT, 0); /* out of the way: only track 1's heard */
    CHECK(plays_back(44100u + 100u, forwards_long));
}

/* Recording round a loop (the owner, 2026-12-04): the loop's end ends the take and the tape plays on round it; with
 * shift + green's click, overdub on every pass (the OP-1's way). */
static void test_loop_recording(void)
{
    for (int dub = 0; dub < 2; dub++) {
        use_clock = &fast_clock;
        start();
        use_clock = 0;
        press(JIM_MKEY_S3, 0); /* loop on: the bar the head is in, 0:00.0-0:00.5 */
        CHECK(note_is("tape.loop", "on"));
        CHECK(note_is("tape.loop_span", "0:00.0-0:00.5"));
        CHECK(note_is("tape.loop_rec", "stops"));
        if (dub) {
            send(JIM_EVENT_TAP, JIM_PARAM_SHIFT + 1u, 0, 0, 0);
            CHECK(note_is("tape.loop_rec", "overdub"));
        }
        send(JIM_EVENT_KEY, JIM_MKEY_REC, 1, 0, 0);
        press(JIM_MKEY_PLAY, 0);
        send(JIM_EVENT_KEY, JIM_MKEY_REC, 0, 0, 0);
        run(22050u - 100u, 1);
        CHECK(note_is("tape.transport", "rec"));
        run(1000, 1); /* round once */
        CHECK(note_is("tape.transport", dub ? "rec" : "play"));
        run(2u * 22050u, 1); /* twice more */
        CHECK(note_is("tape.transport", dub ? "rec" : "play"));
        press(JIM_MKEY_STOP, 0);
        CHECK(note_is("tape.takes", "1"));
        CHECK(note_is("tape.take", "0:00.0-0:00.5"));
    }
}

/* Loop points snap to bars (the owner, 2026-12-04): loop in and out on the nearest bar line, green a bar a detent,
 * the bar's number flashing green a second. */
static void test_loop_snaps_to_bars(void)
{
    use_clock = &fast_clock; /* a bar: 0.5 s */
    start();
    use_clock = 0;
    press(JIM_MKEY_PLAY, 0);
    run(30000, 0); /* the head at 0:00.68: the nearest bar line 0:00.5 */
    press(JIM_MKEY_STOP, 0);
    press(JIM_MKEY_STOP, 0);
    press(JIM_MKEY_S1, 0); /* loop in */
    CHECK(note_is("tape.loop_span", "0:00.5-0:01.0"));
    CHECK(note_is("tape.snap", "2")); /* bar 2's number, green */
    send(JIM_EVENT_TURN, 1, 0, 0, 2); /* green: the end two bars on */
    CHECK(note_is("tape.loop_span", "0:00.5-0:02.0"));
    CHECK(note_is("tape.snap", "5"));
    send(JIM_EVENT_TURN, 1, 0, 0, -9); /* never shorter than a bar */
    CHECK(note_is("tape.loop_span", "0:00.5-0:01.0"));
    send(JIM_EVENT_TURN, 5, 0, 0, -1); /* shift + green: the start a bar earlier */
    CHECK(note_is("tape.loop_span", "0:00.0-0:01.0"));
    run(44100, 0);
    CHECK(note_is("tape.snap", "")); /* the flash over */
}

/* Shift + an arrow: a bar back or on, looping or not; playing round a loop, the loop moves by its length when the pass
 * ends, shown until then (the owner, 2026-12-04). Stop twice: the loop's start. */
static void test_shift_arrows_and_stop_twice(void)
{
    use_clock = &fast_clock;
    start();
    use_clock = 0;
    press(JIM_MKEY_S3, 0); /* loop on: 0:00.0-0:00.5 */
    press(JIM_MKEY_RIGHT, 1); /* stopped: the head a bar on, the loop where it was */
    CHECK(note_is("tape.time", "0:00.5"));
    CHECK(note_is("tape.loop_span", "0:00.0-0:00.5"));
    press(JIM_MKEY_LEFT, 1);
    CHECK(note_is("tape.time", "0:00.0"));
    press(JIM_MKEY_PLAY, 0);
    run(4410, 0);
    press(JIM_MKEY_RIGHT, 1); /* playing round the loop: the next loop, not yet */
    CHECK(note_is("tape.next_loop", "set"));
    CHECK(note_is("tape.loop_span", "0:00.0-0:00.5"));
    run(22050, 0); /* round: now the next */
    CHECK(note_is("tape.next_loop", "none"));
    CHECK(note_is("tape.loop_span", "0:00.5-0:01.0"));
    CHECK(note_is("tape.time", "0:00.6"));
    press(JIM_MKEY_STOP, 0);
    press(JIM_MKEY_STOP, 0); /* twice: the loop's start */
    CHECK(note_is("tape.time", "0:00.5"));
}

/* Rec held while the tape plays round a loop records on round it, overdubbing, until let go (the owner, 2026-12-04). */
static void test_punch_round_the_loop(void)
{
    use_clock = &fast_clock;
    start();
    use_clock = 0;
    press(JIM_MKEY_S3, 0); /* loop on: 0:00.0-0:00.5 */
    press(JIM_MKEY_PLAY, 0);
    run(1000, 1);
    send(JIM_EVENT_KEY, JIM_MKEY_REC, 1, 0, 0); /* rec held */
    run(30000, 1); /* past the loop's end */
    CHECK(note_is("tape.transport", "rec"));
    send(JIM_EVENT_KEY, JIM_MKEY_REC, 0, 0, 0);
    CHECK(note_is("tape.transport", "play"));
    press(JIM_MKEY_STOP, 0);
}

/* The settings (the settings page): stop inertia off stops at once; the loop's end; both kept. */

/* ---- issue #78: the stems, into a folder that checks every sample as it comes ---- */

static jim_storage_status f_state;
static struct {
    int open, busy_once, removes, closes, drops, opens;
    unsigned track;              /* the file open: track1.wav -> 0 */
    uint32_t bytes, wrong, nonzero, take_most; /* body bytes taken; samples not as expected; and not silent */
    uint8_t low;                 /* a sample's first byte, its second still to come */
    uint32_t whole[JIM_TAPE_TRACKS]; /* a file made whole: its samples (0: none) */
    uint8_t head[44];
} f;
static int32_t (*f_expect)(unsigned track, uint32_t i); /* what sample i of a track's stem must be */

static int32_t f_done(int32_t r)
{
    f_state.result = r;
    f_state.done++;
    return JIM_ASKED;
}

static int32_t f_list(const jim_storage_service *s, uint32_t index, jim_storage_entry *out)
{
    (void)s;
    (void)index;
    (void)out;
    return f_done(JIM_STORAGE_NO_FILE);
}

static int32_t f_get(const jim_storage_service *s, const char *name, uint32_t offset, void *into, uint32_t max)
{
    (void)s;
    (void)name;
    (void)offset;
    (void)into;
    (void)max;
    return f_done(JIM_STORAGE_NO_FILE);
}

static int32_t f_put(const jim_storage_service *s, const char *name, const void *data, uint32_t bytes)
{
    (void)s;
    (void)name;
    (void)data;
    (void)bytes;
    return f_done(0);
}

static unsigned f_track_of(const char *name)
{
    return name[0] == 't' && name[1] == 'r' && name[2] == 'a' && name[3] == 'c' && name[4] == 'k' && name[5] >= '1' && name[5] <= '8' && jim_str_equal(name + 6, ".wav")
               ? (unsigned)(name[5] - '1') : 99u;
}

static int32_t f_remove(const jim_storage_service *s, const char *name)
{
    (void)s;
    const unsigned t = f_track_of(name);
    f.removes++;
    if (t < JIM_TAPE_TRACKS) {
        f.whole[t] = 0;
    }
    return f_done(t < JIM_TAPE_TRACKS ? 0 : JIM_STORAGE_NO_FILE);
}

static int32_t f_open(const jim_storage_service *s, const char *name, uint32_t head_bytes)
{
    (void)s;
    if (f.busy_once) { /* another file being written: asked again */
        f.busy_once = 0;
        return f_done(JIM_STORAGE_BUSY);
    }
    const unsigned t = f_track_of(name);
    if (f.open || t >= JIM_TAPE_TRACKS || head_bytes != 44u) {
        return f_done(JIM_STORAGE_REFUSED);
    }
    f.open = 1;
    f.opens++;
    f.track = t;
    f.bytes = 0;
    return f_done(0);
}

static int32_t f_append(const jim_storage_service *s, const void *data, uint32_t bytes)
{
    (void)s;
    if (!f.open) {
        return f_done(JIM_STORAGE_REFUSED);
    }
    const uint8_t *d = data;
    const uint32_t n = bytes < f.take_most ? bytes : f.take_most; /* takes some, as a busy store does */
    for (uint32_t i = 0; i < n; i++, f.bytes++) {
        if (!(f.bytes & 1u)) {
            f.low = d[i];
            continue;
        }
        const int32_t v = (int16_t)(uint16_t)(f.low | (uint32_t)d[i] << 8);
        const int32_t want = f_expect ? f_expect(f.track, f.bytes >> 1) : v;
        f.nonzero += v != 0;
        if (v != want && f.wrong++ < 3u) {
            test_print("    track ");
            test_print_int((int32_t)f.track + 1);
            test_print(" sample ");
            test_print_int((int32_t)(f.bytes >> 1));
            test_print(": ");
            test_print_int(v);
            test_print(" (wanted ");
            test_print_int(want);
            test_print(")\n");
        }
    }
    return f_done((int32_t)n);
}

static uint32_t f_u32(const uint8_t *b)
{
    return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
}

static int32_t f_close(const jim_storage_service *s, const void *head)
{
    (void)s;
    if (!f.open) {
        return f_done(JIM_STORAGE_REFUSED);
    }
    if (!head) {
        f.open = 0;
        f.drops++;
        return f_done(0);
    }
    if (f.closes++ % 2u == 0u) {
        return f_done(1); /* not done yet: asked again */
    }
    const uint8_t *h = head;
    for (unsigned i = 0; i < 44u; i++) {
        f.head[i] = h[i];
    }
    f.open = 0;
    f.whole[f.track] = f_u32(h + 40) == f.bytes && f_u32(h + 4) == 36u + f.bytes ? f.bytes / 2u : 0xFFFFFFFFu;
    return f_done(0);
}

static const jim_storage_service f_store = { &f_state, f_list, f_get, f_put, f_remove, f_open, f_append, f_close };

static void f_reset(void)
{
    f = (__typeof__(f)){ 0 };
    f.take_most = 3001u; /* an odd count: a sample split between two requests */
    f_state = (jim_storage_status){ 0 };
    f_expect = 0;
}

static void stems_go(void)
{
    send(JIM_EVENT_SETTING_PRESS, 2, 0, 0, 0);
}

/* "bounce stems"' choices: ready, track 1-8, done, failed; while it runs, busy too (JIM_SETTING_BUSY) */
#define SHOWN_DONE 9u
#define SHOWN_FAILED 10u
static uint32_t stems_shown(void)
{
    return jim_engine_tape.setting(state, 2) & ~JIM_SETTING_ACTION; /* an action: always (test_erase_tape) */
}

/* Track 1's stem: forwards()'s 1000 samples; track 2's: 300 of silence, then its take of 500. */
static uint32_t t2_first;
static int32_t two_tracks(unsigned track, uint32_t i)
{
    if (track == 0u) {
        return forwards(i);
    }
    return i < 300u ? 0 : faded((int32_t)((t2_first + i - 300u) & 0x3FFFu), i - 300u, 500u);
}

static void test_stems_bounced(void)
{
    f_reset();
    use_store = &f_store;
    start();
    use_store = 0;
    send(JIM_EVENT_SETTING, 0, 0, 0, 0); /* stops at once: track 2's take where the head stops */
    record(1000);
    press(JIM_MKEY_T2, 0);
    to_start();
    press(JIM_MKEY_PLAY, 0);
    run(300, 0);
    press(JIM_MKEY_STOP, 0);
    t2_first = (uint32_t)ramp;
    send(JIM_EVENT_KEY, JIM_MKEY_REC, 1, 0, 0);
    press(JIM_MKEY_PLAY, 0);
    send(JIM_EVENT_KEY, JIM_MKEY_REC, 0, 0, 0);
    run(500, 1);
    press(JIM_MKEY_STOP, 0);
    press(JIM_MKEY_STOP, 0);
    f_expect = two_tracks;
    f.busy_once = 1;
    CHECK_EQ_I(stems_shown(), 0); /* "ready" */
    stems_go();
    CHECK_EQ_I(stems_shown(), 1u | JIM_SETTING_BUSY); /* track 1, busy: its row shows loading */
    for (int i = 0; i < 400 && stems_shown() != SHOWN_DONE; i++) {
        idle_passes();
    }
    CHECK_EQ_I(stems_shown(), SHOWN_DONE); /* done */
    CHECK_EQ_I(f.wrong, 0);
    CHECK_EQ_I(f.whole[0], 1000);
    CHECK_EQ_I(f.whole[1], 800);
    CHECK_EQ_I(f.opens, 2);
    CHECK_EQ_I(f.removes, 6); /* the empty tracks' old stems */
    CHECK(f.nonzero > 1000u);
    CHECK(!f.open);
    CHECK_EQ_I(f_u32(f.head + 24), 44100);
    CHECK(f.head[22] == 1u && f.head[34] == 16u);
}

/* Turned back while it runs: the file being written dropped, the setting ready again; started while the tape plays:
 * refused. */
static void test_stems_stopped(void)
{
    f_reset();
    use_store = &f_store;
    start();
    use_store = 0;
    record(1000);
    f.take_most = 2u;
    stems_go();
    idle_passes();
    idle_passes();
    CHECK(f.open);
    send(JIM_EVENT_SETTING_PRESS, 2, 0, 0, 0); /* pressed again */
    idle_passes();
    idle_passes();
    CHECK(!f.open);
    CHECK_EQ_I(f.drops, 1);
    CHECK_EQ_I(stems_shown(), 0);
    CHECK_EQ_I(f.whole[0], 0);
    press(JIM_MKEY_PLAY, 0);
    stems_go();
    CHECK_EQ_I(stems_shown(), SHOWN_FAILED); /* failed: the tape runs */
    press(JIM_MKEY_STOP, 0);
    press(JIM_MKEY_STOP, 0);
    f.take_most = 3001u;
    stems_go();
    for (int i = 0; i < 400 && stems_shown() != SHOWN_DONE; i++) {
        idle_passes();
    }
    CHECK_EQ_I(stems_shown(), SHOWN_DONE);
    CHECK_EQ_I(f.whole[0], 1000);
    /* no folder: refused */
    start();
    stems_go();
    CHECK_EQ_I(stems_shown(), SHOWN_FAILED);
}

static void test_settings(void)
{
    start();
    CHECK(jim_engine_tape.settings && jim_str_equal(jim_engine_tape.settings[0].name, "stop inertia"));
    CHECK_EQ_I(jim_engine_tape.setting(state, 0), 4); /* 0.75 s */
    CHECK_EQ_I(jim_engine_tape.setting(state, 1), 0); /* stops recording */
    send(JIM_EVENT_SETTING, 0, 0, 0, 0); /* inertia off */
    send(JIM_EVENT_SETTING, 1, 0, 0, 1); /* the loop's end overdubs */
    CHECK_EQ_I(jim_engine_tape.setting(state, 0), 0);
    CHECK(note_is("tape.loop_rec", "overdub"));
    record(4000);
    press(JIM_MKEY_PLAY, 0);
    run(4000, 0);
    press(JIM_MKEY_STOP, 0); /* once: at rest at once, no running down */
    const char *at = note("tape.time");
    char was[16];
    jim_str_copy(was, sizeof was, at);
    run(BLOCK * 8u, 0);
    CHECK(note_is("tape.time", was));
    uint8_t saved[64];
    const uint32_t n = jim_engine_tape.save(state, saved, sizeof saved);
    start();
    CHECK_EQ_I(jim_engine_tape.load(state, saved, n, jim_engine_tape.state_version), 0);
    CHECK_EQ_I(jim_engine_tape.setting(state, 0), 0);
    CHECK_EQ_I(jim_engine_tape.setting(state, 1), 1);
    saved[10] = 0xFF; /* what was saved before (the out level's byte): as at start */
    CHECK_EQ_I(jim_engine_tape.load(state, saved, n, jim_engine_tape.state_version), 0);
    CHECK_EQ_I(jim_engine_tape.setting(state, 0), 4);
}

/* Settings, "erase tape" (issue #127): a white press asks; unanswered it goes back to ready and nothing is erased; a
 * second press in time empties every track, "erased" a moment, then ready. */
#define ERASE_ROW 3u
static uint32_t erase_shown(void)
{
    return jim_engine_tape.setting(state, ERASE_ROW) & ~JIM_SETTING_ACTION;
}

static void test_erase_tape(void)
{
    start();
    CHECK(jim_str_equal(jim_engine_tape.settings[ERASE_ROW].name, "erase tape"));
    /* the two actions say so (the settings page shows white's click on them); the other two don't */
    CHECK(jim_engine_tape.setting(state, ERASE_ROW) & JIM_SETTING_ACTION);
    CHECK(jim_engine_tape.setting(state, 2) & JIM_SETTING_ACTION);
    CHECK(!(jim_engine_tape.setting(state, 0) & JIM_SETTING_ACTION));
    CHECK(!(jim_engine_tape.setting(state, 1) & JIM_SETTING_ACTION));
    record(4000);
    press(JIM_MKEY_T2, 0);
    record(4000);
    CHECK(note_is("tape.takes", "1"));
    CHECK_EQ_I(erase_shown(), 0); /* ready */
    send(JIM_EVENT_SETTING_PRESS, ERASE_ROW, 0, 0, 0);
    CHECK_EQ_I(erase_shown(), 1); /* sure? */
    run(3u * JIM_SAMPLE_RATE + BLOCK, 0);                     /* not pressed in time */
    CHECK_EQ_I(erase_shown(), 0);
    CHECK(note_is("tape.takes", "1"));
    send(JIM_EVENT_SETTING, ERASE_ROW, 0, 0, 1); /* a turn is no action */
    CHECK_EQ_I(erase_shown(), 0);
    send(JIM_EVENT_SETTING_PRESS, ERASE_ROW, 0, 0, 0);
    run(JIM_SAMPLE_RATE, 0);
    send(JIM_EVENT_SETTING_PRESS, ERASE_ROW, 0, 0, 0); /* again, in time: the whole tape */
    CHECK_EQ_I(erase_shown(), 2); /* erased */
    CHECK(note_is("tape.takes", "0"));
    press(JIM_MKEY_T1, 0);
    CHECK(note_is("tape.takes", "0"));
    run(2u * JIM_SAMPLE_RATE + BLOCK, 0);
    CHECK_EQ_I(erase_shown(), 0);
}

/* Rec held while the tape plays records at once, until let go; the tape plays on (the owner, 2026-12-04). */
/* Issue #127: the tape's steps (the history service). A take is a step once it ends, named by its track; the core
 * undoing it takes it off, doing it again puts it back; put back is no step of its own. Only with the service. */
static void test_history_takes(void)
{
    start(); /* no history service: no steps */
    record(4000);
    idle_passes();
    CHECK_EQ_I(steps.made, 0);
    use_history = 1;
    start();
    record(4000);
    CHECK_EQ_I(steps.made, 0); /* the main loop makes it */
    idle_passes();
    CHECK_EQ_I(steps.made, 1);
    CHECK(step_is(0, "record 1"));
    press(JIM_MKEY_T2, 0);
    to_start();
    record(4000);
    idle_passes();
    CHECK(step_is(1, "record 2"));
    CHECK(note_is("tape.takes", "1"));
    undo_step(steps.id[1], 1);
    CHECK(note_is("tape.takes", "0"));
    idle_passes();
    CHECK_EQ_I(steps.made, 2); /* put back: no step */
    undo_step(steps.id[1], 0);
    CHECK(note_is("tape.takes", "1"));
    undo_step(steps.id[1], 1);
    undo_step(steps.id[0], 1);
    press(JIM_MKEY_T1, 0);
    CHECK(note_is("tape.takes", "0"));
    undo_step(steps.id[0], 0); /* done again: the take, as recorded */
    CHECK(note_is("tape.takes", "1"));
    CHECK(plays_back(1100, forwards_4000));
    /* the edits: lift, and the clipboard keeps what it took when the lift is undone */
    to_start();
    press(JIM_MKEY_LIFT, 0);
    idle_passes();
    CHECK(step_is(2, "lift"));
    CHECK(note_is("tape.takes", "0"));
    undo_step(steps.id[2], 1);
    CHECK(note_is("tape.takes", "1"));
    CHECK(note_is("tape.clip", "1"));
    /* the test's memory keeps two steps: the oldest's record is the third's now, and its undo does nothing */
    undo_step(steps.id[0], 1);
    CHECK(note_is("tape.takes", "1"));
    use_history = 0;
}

/* The speed (white, endless: the tape keeps it) and a slide (shift + blue): one step once the turns rest. */
static void test_history_speed_and_slide(void)
{
    use_history = 1;
    start();
    char was[16], now[16];
    jim_str_copy(was, sizeof was, note("tape.speed"));
    send(JIM_EVENT_TURN, 2, 0, 0, 1); /* P_SPEED */
    run(BLOCK, 0);
    send(JIM_EVENT_TURN, 2, 0, 0, 1);
    jim_str_copy(now, sizeof now, note("tape.speed"));
    CHECK(!jim_str_equal(was, now));
    idle_passes();
    CHECK_EQ_I(steps.made, 0); /* still turning */
    run(JIM_SAMPLE_RATE * 7u / 10u, 0);
    idle_passes();
    CHECK_EQ_I(steps.made, 1);
    CHECK(step_is(0, "speed"));
    undo_step(steps.id[0], 1);
    CHECK(note_is("tape.speed", was));
    undo_step(steps.id[0], 0);
    CHECK(note_is("tape.speed", now));

    record(4000);
    idle_passes();
    CHECK(step_is(1, "record 1"));
    to_start();
    char at[24];
    jim_str_copy(at, sizeof at, note("tape.take"));
    for (int i = 0; i < 3; i++) { /* three detents of a slide */
        send(JIM_EVENT_TURN, 4, 0, 0, 1);
        run(BLOCK, 0);
        jim_engine_tape.background(state);
    }
    CHECK_EQ_I(steps.made, 2);
    run(JIM_SAMPLE_RATE * 7u / 10u, 0);
    idle_passes();
    CHECK_EQ_I(steps.made, 3);
    CHECK(step_is(2, "slide"));
    to_start();
    CHECK(!jim_str_equal(note("tape.take"), at));
    undo_step(steps.id[2], 1); /* the three detents, one undo */
    CHECK(note_is("tape.take", at));
    use_history = 0;
}

/* What a kept step puts back is kept: a take undone, its room isn't recorded into while it can be done again. Erased
 * (the owner, 2026-12-20): no step, the steps before it wiped from the history, and the room is recorded into again. */
static void test_history_keeps_its_sound(void)
{
    use_history = 1;
    start();
    reclaim_first = (uint32_t)ramp;
    record(2u * 44100u);
    idle_passes();
    CHECK(step_is(0, "record 1"));
    undo_step(steps.id[0], 1);
    CHECK(note_is("tape.takes", "0"));
    idle_passes();
    press(JIM_MKEY_T2, 0); /* recorded after the undo: not over the first take's sound */
    to_start();
    record(22050);
    idle_passes();
    CHECK(step_is(1, "record 2"));
    undo_step(steps.id[1], 1);
    undo_step(steps.id[0], 0);
    press(JIM_MKEY_T1, 0);
    CHECK(note_is("tape.takes", "1"));
    CHECK(plays_back(2u * 44100u + 100u, from_ramp));
    /* erased: wiped, no step; the steps' records gone (their undo does nothing); the room recorded into again */
    const unsigned made = steps.made;
    erase_tape();
    idle_passes();
    CHECK_EQ_I(steps.wiped, 1);
    CHECK_EQ_I(steps.made, made);
    undo_step(steps.id[0], 0);
    CHECK(note_is("tape.takes", "0"));
    to_start();
    reclaim_first = (uint32_t)ramp;
    record(2u * 44100u);
    CHECK(note_is("tape.say", "none"));
    CHECK(plays_back(2u * 44100u + 100u, from_ramp));
    use_history = 0;
}

static void test_punch_in(void)
{
    start();
    press(JIM_MKEY_PLAY, 0);
    run(10000, 1);
    CHECK(note_is("tape.takes", "0"));
    send(JIM_EVENT_KEY, JIM_MKEY_REC, 1, 0, 0);
    CHECK(note_is("tape.transport", "rec"));
    run(10000, 1);
    send(JIM_EVENT_KEY, JIM_MKEY_REC, 0, 0, 0);
    CHECK(note_is("tape.transport", "play"));
    run(10000, 1);
    press(JIM_MKEY_STOP, 0);
    CHECK(note_is("tape.takes", "1"));
    CHECK(note_is("tape.take", "none")); /* the head ran on past it */
    /* stopped, rec alone records nothing */
    send(JIM_EVENT_KEY, JIM_MKEY_REC, 1, 0, 0);
    CHECK(note_is("tape.transport", "stop"));
    send(JIM_EVENT_KEY, JIM_MKEY_REC, 0, 0, 0);
}

/* Tracks 1-4 on T1-T4, 5-8 with shift (the owner, 2026-12-04: the latch gone); shift held lights all eight; shift +
 * orange zooms. */
static void test_tracks_and_zoom(void)
{
    start();
    press(JIM_MKEY_T2, 0);
    CHECK(note_is("tape.track", "2"));
    press(JIM_MKEY_T2, 0); /* again: still 2 */
    CHECK(note_is("tape.track", "2"));
    press(JIM_MKEY_T2, 1); /* shift: 6 */
    CHECK(note_is("tape.track", "6"));
    press(JIM_MKEY_T4, 1);
    CHECK(note_is("tape.track", "8"));
    press(JIM_MKEY_T4, 0);
    CHECK(note_is("tape.track", "4"));
    send(JIM_EVENT_KEY, JIM_MKEY_SHIFT, 1, 1, 0); /* shift held: all eight lit */
    CHECK(note_is("tape.lit", "8"));
    send(JIM_EVENT_KEY, JIM_MKEY_SHIFT, 0, 0, 0);
    CHECK(note_is("tape.lit", "1"));
    send(JIM_EVENT_TURN, 7, 0, 0, -1); /* shift + orange: zoomed out */
    CHECK(note_is("tape.zoom", "16 s"));
    CHECK(note_is("tape.popup", "16 s"));
    send(JIM_EVENT_TURN, 7, 0, 0, 9);
    CHECK(note_is("tape.zoom", "1 s"));
}

/* Bouncing, the meter shows what is recorded: the other tracks too (the owner, 2026-12-04). */
static void test_bounce_meter(void)
{
    start();
    record(22050); /* track 1: the ramp */
    press(JIM_MKEY_T2, 0);
    press(JIM_MKEY_STOP, 0); /* at rest at once */
    run(88200, 0); /* the meter falls from the recording */
    to_start();
    press(JIM_MKEY_PLAY, 0);
    run(4000, 0); /* track 1 plays, nothing comes in */
    CHECK(note_is("tape.meter", "0"));
    send(JIM_EVENT_TAP, 3, 0, 0, 0); /* bounce on */
    run(4000, 0);
    CHECK(!jim_str_equal(note("tape.meter"), "0"));
    press(JIM_MKEY_STOP, 0);
}

/* The tape tells the state (ADR 0012): play from stopped, a loop going round, the count-in's end LOCATE the
 * clock at the head, nothing while it just plays on; its speed is the rate; a tempo set elsewhere (the rate back to
 * 1) is its speed back to 0 (the owner's OP-1 rule). */
static void test_cue(void)
{
    static const jim_clock clock = { 0, 0, 15052800u, 12000, 4, 0 };
    use_clock = &clock;
    start();
    use_clock = 0;
    press(JIM_MKEY_PLAY, 0);
    CHECK_EQ_I(located(), 0);
    forgotten();
    run(10000, 0);
    CHECK_EQ_I(located(), -1);
    CHECK_EQ_I(song->clock.running, 1); /* START, from the tape */
    press(JIM_MKEY_S3, 0); /* loop on: the first bar, 0-88200 */
    run(88200u - 10000u + 64u, 0);
    CHECK(located() >= 0 && located() < 64); /* round: the clock back with it */
    CHECK(note_is("tape.bar", "1.1"));
    /* +12 semitones: the rate twice; the host's clock runs twice as fast, the grid (and the bars) stay on the tape,
     * and a LOCATE is in the tape's frames */
    press(JIM_MKEY_S3, 0); /* loop off */
    send(JIM_EVENT_TURN, 2, 0, 0, 12); /* white: +12 */
    run(BLOCK, 0);
    CHECK_EQ_I(song->rate_q16, 131072);
    jim_host_transport_clock(song->clock.tick, song->clock.tick_fraction, 15052800u / 2u); /* heard: 240 BPM */
    to_start();
    press(JIM_MKEY_STOP, 0);
    press(JIM_MKEY_STOP, 0);
    send(JIM_EVENT_TURN, 0, 0, 0, 0);
    forgotten();
    press(JIM_MKEY_PLAY, 0);
    run(44100, 0); /* a second: 88200 tape samples, a bar */
    press(JIM_MKEY_STOP, 0);
    press(JIM_MKEY_STOP, 0);
    CHECK(note_is("tape.bar", "2.1")); /* a 4/4 bar at 120 on the tape */
    forgotten();
    press(JIM_MKEY_PLAY, 0);
    CHECK(located() >= 88190 && located() <= 88210);
    /* a tempo set (the metronome): the rate back to 1, the tape's speed back to 0 at its next block */
    CHECK_EQ_I(jim_transport_tempo(jim_host_transport_other(), 9000), 0);
    run(BLOCK, 0);
    CHECK(note_is("tape.speed", "0 st"));
    CHECK_EQ_I(song->rate_q16, 65536);
    press(JIM_MKEY_STOP, 0);
}

/* Backwards round a loop that begins at the tape's start: on round from the loop's end (E477: it stopped at 0). */
static void test_reversed_round_the_start(void)
{
    use_clock = &fast_clock;
    start();
    use_clock = 0;
    record(22050);
    to_start();
    press(JIM_MKEY_S3, 0); /* loop on: the first bar, 0:00.0-0:00.5 */
    press(JIM_MKEY_PLAY, 1); /* backwards */
    run(11025, 0);
    CHECK(run(BLOCK, 0) != 0);
    CHECK(note_is("tape.time", "0:00.2"));
    press(JIM_MKEY_STOP, 0);
}

/* Looping, lift takes the region between the loop points; drop puts it back at the head. */
static void test_region_lift(void)
{
    use_clock = &fast_clock;
    start();
    use_clock = 0;
    record(44100);
    to_start();
    press(JIM_MKEY_S3, 0); /* loop on: the first bar, 0:00.0-0:00.5 */
    press(JIM_MKEY_LIFT, 0);
    CHECK(note_is("tape.clip", "1"));
    CHECK(note_is("tape.takes", "1"));
    press(JIM_MKEY_S3, 0); /* loop off */
    CHECK(note_is("tape.take", "none")); /* the hole at the head */
    press(JIM_MKEY_DROP, 0);
    CHECK(note_is("tape.takes", "2"));
    CHECK(note_is("tape.time", "0:00.5"));
    CHECK(plays_back(44100, forwards_long));
}

/* Shift + lift takes the takes under the head on every track; drop puts each back on its own track. */
static void test_lift_all_tracks(void)
{
    start();
    record(22050);
    to_start();
    press(JIM_MKEY_T4, 0); /* track 4 */
    record(22050);
    to_start();
    press(JIM_MKEY_T4, 1); /* shift + T4: track 8 */
    record(22050);
    to_start();
    press(JIM_MKEY_T4, 0);
    press(JIM_MKEY_LIFT, 1); /* shift + lift: all eight tracks (the owner, 2026-12-04) */
    CHECK(note_is("tape.clip", "3"));
    CHECK(note_is("tape.takes", "0"));
    press(JIM_MKEY_T4, 1);
    CHECK(note_is("tape.takes", "0")); /* track 8's too */
    press(JIM_MKEY_T1, 1); /* track 5: drop puts each back on its own track */
    press(JIM_MKEY_DROP, 0);
    CHECK(note_is("tape.takes", "0"));
    press(JIM_MKEY_T4, 1);
    CHECK(note_is("tape.takes", "1"));
    press(JIM_MKEY_T4, 0);
    CHECK(note_is("tape.takes", "1"));
    press(JIM_MKEY_T1, 0);
    CHECK(note_is("tape.takes", "1"));
}

/* A stopped tape is silent: its sound follows its motion, as a tape head's does, not the sample under the head held. */
static void test_stopped_is_silent(void)
{
    start();
    record(4000);
    to_start();
    press(JIM_MKEY_PLAY, 0);
    CHECK(run(2000, 0) != 0); /* the ramp plays */
    press(JIM_MKEY_STOP, 0);
    press(JIM_MKEY_STOP, 0); /* again: no running down */
    run(BLOCK * 16u, 0);
    CHECK_EQ_I(run(BLOCK, 0), 0);
}

/* At rest: the live sound through in full, the tracks silent, and with a bounce too the meter shows nothing (a bounce
 * records what is heard: E477), so the page settles. */
static void test_still(void)
{
    start();
    record(22050); /* track 1: the ramp */
    to_start();
    press(JIM_MKEY_PLAY, 0);
    run(3000, 0);
    press(JIM_MKEY_STOP, 0);
    press(JIM_MKEY_STOP, 0); /* at rest at once, the head on the ramp at about 3000 */
    run(BLOCK * 16u, 0);
    CHECK_EQ_I(run(BLOCK, 0), 0); /* silent */
    ramp = 100;
    CHECK_EQ_I(run(1, 1) >> 16, 100); /* the live sound through, in full (off the tape's page) */
    press(JIM_MKEY_T2, 0); /* track 2 */
    run(88200, 0); /* the meter falls from the playing */
    CHECK(note_is("tape.meter", "0"));
    send(JIM_EVENT_TAP, 3, 0, 0, 0); /* bounce on: track 1 is under the head, and still */
    run(4000, 0);
    CHECK_EQ_I(run(BLOCK, 0), 0); /* and still silent */
    CHECK(note_is("tape.meter", "0"));
    CHECK(!jim_engine_tape.animating(state)); /* E307: and the page settles (its meter fell to 0, not short of it) */
}

/* Stop runs the reels down (the owner, 2026-12-03: "like the weight of a vinyl deck"): from normal speed the tape
 * slows evenly to rest in 0.74 s, 16384 samples on (here 16400: the speed falls a block at a time), still sounding as
 * it goes, then silent. Stop again while it runs down: at rest at once. */
static uint32_t count_start; /* the ramp's value on the frame recording began */

static int32_t from_count(uint32_t frame)
{
    return frame < 1000u ? faded((int32_t)((count_start + frame) & 0x3FFFu), frame, 1000u) : 0;
}

/* Runs `frames` with the ramp as input and returns the largest output, the click's. */
static int32_t loudest(uint32_t frames)
{
    int32_t most = 0;
    while (frames) {
        const uint32_t n = frames < BLOCK ? frames : BLOCK;
        for (uint32_t i = 0; i < n; i++) {
            in_l[i] = in_r[i] = 0;
        }
        jim_engine_tape.process(state, in_l, in_r, out_l, out_r, n);
        for (uint32_t i = 0; i < n; i++) {
            const int32_t v = out_l[i] < 0 ? -(out_l[i] >> 16) : out_l[i] >> 16;
            most = v > most ? v : most;
        }
        frames -= n;
    }
    return most;
}

/* The count-in (the owner, 2026-12-03): green's click turns it on; record + play then counts a bar, clicking, the tape
 * still, and records from the frame the bar after it starts, whatever the block size. No clock: 4 beats at 120 BPM
 * from the press, 88200 frames. */
static void test_count_in(void)
{
    start();
    CHECK(note_is("tape.count_in", "off"));
    send(JIM_EVENT_TAP, 1, 0, 0, 0);
    CHECK(note_is("tape.count_in", "on"));
    send(JIM_EVENT_KEY, JIM_MKEY_REC, 1, 0, 0);
    press(JIM_MKEY_PLAY, 0);
    send(JIM_EVENT_KEY, JIM_MKEY_REC, 0, 0, 0);
    CHECK(note_is("tape.transport", "count"));
    CHECK(note_is("tape.count", "0"));
    CHECK(loudest(BLOCK) > 8000); /* the first beat's click, at once (half scale, the accent) */
    CHECK(note_is("tape.count", "1"));
    loudest(2000u - BLOCK);                   /* its 40 ms */
    CHECK(loudest(22050u - 2000u - 8u) == 0); /* then nothing until the next beat; the tape is still */
    CHECK(loudest(16) > 2000);                /* the second, smaller */
    CHECK(note_is("tape.count", "2"));
    loudest(88199u - 22058u); /* to the last frame of the bar */
    CHECK(note_is("tape.transport", "count"));
    CHECK(note_is("tape.time", "0:00.0"));
    run(1, 1); /* still counting */
    count_start = (uint32_t)ramp;
    run(1000, 1); /* recording, from this block's first frame: 88200 */
    CHECK(note_is("tape.transport", "rec"));
    press(JIM_MKEY_STOP, 0);
    CHECK(note_is("tape.takes", "1"));
    CHECK(note_is("tape.take", "0:00.0-0:00.0"));
    CHECK(plays_back(1100, from_count));
    /* stop while counting: nothing recorded */
    send(JIM_EVENT_KEY, JIM_MKEY_REC, 1, 0, 0);
    press(JIM_MKEY_PLAY, 0);
    send(JIM_EVENT_KEY, JIM_MKEY_REC, 0, 0, 0);
    run(30000, 1);
    press(JIM_MKEY_STOP, 0);
    CHECK(note_is("tape.transport", "stop"));
    CHECK(note_is("tape.takes", "1"));
    CHECK(note_is("tape.time", "0:00.0")); /* the tape never moved */
    send(JIM_EVENT_TAP, 1, 0, 0, 0); /* off: record + play records at once */
    send(JIM_EVENT_KEY, JIM_MKEY_REC, 1, 0, 0);
    press(JIM_MKEY_PLAY, 0);
    CHECK(note_is("tape.transport", "rec"));
    send(JIM_EVENT_KEY, JIM_MKEY_REC, 0, 0, 0);
}

/* Rec held and a keyboard key (the owner, 2026-12-04): the host asks the state to record (RECORD); the tape
 * records at once (the count-in skipped: it would lose the note) and carries on after rec and the key are let go,
 * until stop. A second key while recording changes nothing. */
static void test_rec_and_a_key(void)
{
    static const jim_clock clock = { 0, 0, 15052800u, 12000, 4, 0 };
    use_clock = &clock;
    start();
    use_clock = 0;
    send(JIM_EVENT_TAP, 1, 0, 0, 0); /* the count-in on: a key still records at once */
    send(JIM_EVENT_KEY, JIM_MKEY_REC, 1, 0, 0);
    CHECK(note_is("tape.transport", "stop"));
    CHECK_EQ_I(jim_transport_record(jim_host_transport_other(), 1), 0); /* the shell's, for rec held and a key */
    run(BLOCK, 1);
    CHECK(note_is("tape.transport", "rec"));
    CHECK_EQ_I(song->clock.running, 1); /* the tape says it rolls */
    send(JIM_EVENT_KEY, JIM_MKEY_REC, 0, 0, 0);
    run(10000, 1);
    CHECK(note_is("tape.transport", "rec"));
    send(JIM_EVENT_KEY, JIM_MKEY_REC, 1, 0, 0);
    (void)jim_transport_record(jim_host_transport_other(), 1); /* again: the same take goes on */
    send(JIM_EVENT_KEY, JIM_MKEY_REC, 0, 0, 0);
    run(10000, 1);
    press(JIM_MKEY_STOP, 0);
    run(BLOCK, 0);
    CHECK(note_is("tape.takes", "1"));
    CHECK_EQ_I(song->recording, 0);
    CHECK_EQ_I(song->clock.running, 0);
}

/* The settings kept across restarts (the owner, 2026-12-04): speed, track, count-in and the loop saved, then loaded
 * into a fresh tape (as the host does, live); another version refused. */
static void test_settings_saved(void)
{
    start();
    send(JIM_EVENT_TURN, 2, 0, 0, 7); /* white: +7 semitones */
    send(JIM_EVENT_TAP, 1, 0, 0, 0);  /* the count-in on */
    press(JIM_MKEY_T3, 0);            /* track 3 */
    send(JIM_EVENT_TURN, 7, 0, 0, 1); /* shift + orange: zoomed in, 4 s */
    send(JIM_EVENT_TAP, JIM_PARAM_SHIFT + 1u, 0, 0, 0); /* overdub round the loop */
    CHECK(note_is("tape.speed", "+7 st"));
    uint8_t saved[64];
    const uint32_t n = jim_engine_tape.save(state, saved, sizeof saved);
    CHECK(n > 0);
    start();
    CHECK(note_is("tape.speed", "0 st"));
    CHECK(note_is("tape.count_in", "off"));
    CHECK_EQ_I(jim_engine_tape.load(state, saved, n, (uint16_t)(jim_engine_tape.state_version + 1u)), -1);
    CHECK_EQ_I(jim_engine_tape.load(state, saved, n, jim_engine_tape.state_version), 0);
    CHECK(note_is("tape.speed", "+7 st"));
    CHECK(note_is("tape.count_in", "on"));
    CHECK(note_is("tape.track", "3"));
    CHECK(note_is("tape.zoom", "4 s"));
    CHECK(note_is("tape.loop_rec", "overdub"));
    saved[14] = 0xFF, saved[15] = 0; /* a zoom it doesn't have: as at start */
    CHECK_EQ_I(jim_engine_tape.load(state, saved, n, jim_engine_tape.state_version), 0);
    CHECK(note_is("tape.zoom", "8 s"));
    CHECK(note_is("tape.loop_rec", "stops"));
    CHECK_EQ_I(jim_engine_tape.kind, JIM_MODULE_MULTITRACK); /* a multitrack: its load may be given the live state */
}

/* With the host's clock the count-in's beats are the clock's; the transport runs while counting (the tape says START),
 * so the metronome clicks them; the tape only without a state. The clock runs on unheard while stopped, its bars
 * anywhere, so the count first puts it at beat 1 (LOCATE 0, the owner, 2026-12-07: the count's 1 clicked on its 4th):
 * the count begins the block after the press, on the clock's beat 1. 120 BPM, 3/4, the clock half a beat in: the
 * first click BLOCK frames on, recording from BLOCK + 3 x 22050. */
static void test_count_in_follows_the_clock(void)
{
    static const jim_clock clock = { 48, 0, 15052800u, 12000, 3, 0 }; /* tick 48 of 96: half a beat in */
    use_clock = &clock;
    start();
    use_clock = 0;
    send(JIM_EVENT_TAP, 1, 0, 0, 0);
    send(JIM_EVENT_KEY, JIM_MKEY_REC, 1, 0, 0);
    press(JIM_MKEY_PLAY, 0);
    send(JIM_EVENT_KEY, JIM_MKEY_REC, 0, 0, 0);
    CHECK(loudest(BLOCK) == 0);
    CHECK_EQ_I(located(), 0);              /* the clock to beat 1 */
    CHECK_EQ_I(song->clock.running, 1); /* counting: the transport runs, the metronome clicks */
    jim_host_transport_clock(0, 0, clock.frames_per_tick_q16); /* as the core does before the next chunk */
    const uint32_t rec_at = BLOCK + 3u * 22050u;
    CHECK(loudest(BLOCK) == 0);              /* the first beat: the metronome's, not the tape's */
    CHECK(note_is("tape.count", "1"));
    CHECK(loudest(22050u) == 0);             /* the second beat */
    CHECK(note_is("tape.count", "2"));
    loudest(rec_at - 1u - 2u * BLOCK - 22050u);
    CHECK(note_is("tape.transport", "count"));
    CHECK(note_is("tape.count", "3"));
    loudest(1);
    CHECK(note_is("tape.transport", "count")); /* every frame of the bar counted */
    count_start = (uint32_t)ramp;
    run(1000, 1);
    CHECK(note_is("tape.transport", "rec"));
    press(JIM_MKEY_STOP, 0);
    CHECK(plays_back(1100, from_count));
}

/* Already playing, record + play records at once: no count-in (the owner, 2026-12-07); rec held, punched in, then play
 * keeps the same take going after rec is let go. */
static void test_no_count_in_while_playing(void)
{
    start();
    send(JIM_EVENT_TAP, 1, 0, 0, 0); /* the count-in on */
    press(JIM_MKEY_PLAY, 0);
    run(4410, 1);
    send(JIM_EVENT_KEY, JIM_MKEY_REC, 1, 0, 0);
    press(JIM_MKEY_PLAY, 0);
    send(JIM_EVENT_KEY, JIM_MKEY_REC, 0, 0, 0);
    run(BLOCK, 1);
    CHECK(note_is("tape.transport", "rec"));
    press(JIM_MKEY_STOP, 0);
    run(BLOCK, 1);
    press(JIM_MKEY_PLAY, 0);
    run(4410, 1);
    send(JIM_EVENT_KEY, JIM_MKEY_REC, 1, 0, 0); /* punched in */
    run(4410, 1);
    CHECK(note_is("tape.transport", "rec"));
    press(JIM_MKEY_PLAY, 0);
    send(JIM_EVENT_KEY, JIM_MKEY_REC, 0, 0, 0);
    run(4410, 1);
    CHECK(note_is("tape.transport", "rec")); /* still recording, rec let go */
    press(JIM_MKEY_STOP, 0);
    run(BLOCK, 1);
    CHECK(note_is("tape.takes", "2"));       /* the punch and what play kept going: one take */
}

static void test_stop_runs_down(void)
{
    start();
    record(44100);
    to_start();
    press(JIM_MKEY_PLAY, 0);
    run(22050, 0);
    press(JIM_MKEY_STOP, 0);
    CHECK(note_is("tape.transport", "stop"));
    CHECK(run(BLOCK, 0) != 0); /* still sounding */
    run(16384u - BLOCK, 0);    /* halfway in time: three quarters of the way (12296 samples) */
    CHECK(note_is("tape.time", "0:00.7"));
    CHECK(run(BLOCK, 0) != 0);
    run(16384u, 0);
    CHECK(note_is("tape.time", "0:00.8")); /* 22050 + 16400 */
    run(BLOCK * 16u, 0);
    CHECK_EQ_I(run(BLOCK, 0), 0);
    const char *at = note("tape.time");
    char rest[16];
    jim_str_copy(rest, sizeof rest, at);
    run(44100, 0);
    CHECK(note_is("tape.time", rest)); /* at rest */
    /* playing again starts at once; stop twice stops dead */
    press(JIM_MKEY_PLAY, 0);
    run(44100 / 5u, 0);
    CHECK(note_is("tape.time", "0:01.0")); /* 38450 + 8820: full speed from the first frame */
    press(JIM_MKEY_STOP, 0);
    press(JIM_MKEY_STOP, 0);
    jim_str_copy(rest, sizeof rest, note("tape.time"));
    run(44100, 0);
    CHECK(note_is("tape.time", rest));
}

/* The tracks service (m5-mix.md, E285): with tracks lent, process gives each track on its own; their sum is exactly
 * what process adds with none lent. Plays from the start for `frames` with silence in, either way, into `into`
 * (16-bit). */
static q31 track_buffers[JIM_TAPE_TRACKS + 2u][BLOCK];
static void play_into(int16_t *into, uint32_t frames, int by_tracks, uint32_t count)
{
    press(JIM_MKEY_STOP, 0);
    press(JIM_MKEY_STOP, 0); /* again: at rest at once, not running down */
    run(BLOCK * 16u, 0); /* the motion settles at stopped, the same for both */
    to_start();
    press(JIM_MKEY_PLAY, 0);
    q31 **tracks = lent.track;
    for (unsigned t = 0; t < JIM_TAPE_TRACKS + 2u; t++) {
        tracks[t] = track_buffers[t];
    }
    for (uint32_t done = 0; done < frames;) {
        const uint32_t n = frames - done < BLOCK ? frames - done : BLOCK;
        for (uint32_t i = 0; i < n; i++) {
            in_l[i] = in_r[i] = 0;
        }
        if (!by_tracks) {
            jim_engine_tape.process(state, in_l, in_r, out_l, out_r, n);
            for (uint32_t i = 0; i < n; i++) {
                into[done + i] = (int16_t)(out_l[i] >> 16);
            }
        } else {
            uint16_t silent = 0; /* a track may be said to be silent instead of written */
            for (uint32_t t = 0; t < count; t++) {
                tracks[t][0] = tracks[t][n - 1u] = 0x5A5A5A5A;
            }
            lent.silent = done % 3u ? &silent : 0;
            lent.lent = (uint8_t)count;
            jim_engine_tape.process(state, in_l, in_r, out_l, out_r, n);
            lent.lent = 0;
            lent.silent = 0;
            for (uint32_t t = 0; t < count; t++) {
                for (uint32_t i = 0; (silent >> t & 1u) && i < n; i++) {
                    tracks[t][i] = 0;
                }
            }
            for (uint32_t i = 0; i < n; i++) {
                int32_t sum = 0;
                for (uint32_t t = 0; t < count; t++) {
                    sum += tracks[t][i] >> 4; /* each is v * gain exactly: low 4 bits clear */
                    CHECK((tracks[t][i] & 0xF) == 0);
                }
                sum >>= 12;
                into[done + i] = (int16_t)(sum > 32767 ? 32767 : sum < -32768 ? -32768 : sum);
            }
        }
        done += n;
    }
}

static void test_tracks_sum_to_process(void)
{
    static int16_t a[6000], b[6000];
    start();
    CHECK_EQ_I(jim_engine_tape.tracks, JIM_TAPE_TRACKS);
    record(5000);
    press(JIM_MKEY_T2, 0);
    record(3000);
    press(JIM_MKEY_T4, 1); /* track 8 */
    record(4000);
    {
        play_into(a, 6000, 0, 0);
        play_into(b, 6000, 1, JIM_TAPE_TRACKS);
        int bad = 0;
        for (unsigned i = 0; i < 6000; i++) {
            bad += a[i] != b[i];
        }
        CHECK_EQ_I(bad, 0);
        CHECK(a[2000] != 0);
    }
    /* more tracks asked for than it has: the rest silent; fewer: only those written */
    play_into(b, 1000, 1, JIM_TAPE_TRACKS + 2u);
    CHECK_EQ_I(track_buffers[JIM_TAPE_TRACKS][0] | track_buffers[JIM_TAPE_TRACKS + 1u][BLOCK - 1u], 0);
}

/* ---- E353: stereo pairs ---- */

/* Hold one track key, press its neighbour's, let go: the two linked as a stereo pair (or no longer). */
static void link_pair(jim_module_key first, jim_module_key second, int shift)
{
    send(JIM_EVENT_KEY, (uint8_t)first, 1, shift, 0);
    press(second, shift);
    send(JIM_EVENT_KEY, (uint8_t)first, 0, shift, 0);
}

/* What a pair recorded from the stereo input (the ramp left, its negative right) holds, `pair_len` frames long. */
static uint32_t pair_len;
static int32_t pair_left(uint32_t frame)
{
    return frame < pair_len ? faded((int32_t)(frame + 1u), frame, pair_len) : 0;
}

static int32_t pair_right(uint32_t frame)
{
    return frame < pair_len ? faded(-(int32_t)(frame + 1u), frame, pair_len) : 0;
}

/* Plays from the start and checks both sides of every frame: the outputs (the tape alone pans its pairs), or with
 * `by_tracks` the tracks lent to a mixer, tracks `t` and t + 1. */
static int plays_back_lr(uint32_t frames, int32_t (*expect_l)(uint32_t), int32_t (*expect_r)(uint32_t), int by_tracks,
                         unsigned t)
{
    to_start();
    press(JIM_MKEY_PLAY, 0);
    for (unsigned k = 0; k < JIM_TAPE_TRACKS; k++) {
        lent.track[k] = track_buffers[k];
    }
    int bad = 0;
    for (uint32_t done = 0; done < frames;) {
        const uint32_t n = frames - done < BLOCK ? frames - done : BLOCK;
        for (uint32_t i = 0; i < n; i++) {
            in_l[i] = in_r[i] = 0;
        }
        lent.lent = by_tracks ? (uint8_t)JIM_TAPE_TRACKS : 0u;
        jim_engine_tape.process(state, in_l, in_r, out_l, out_r, n);
        lent.lent = 0;
        for (uint32_t i = 0; i < n; i++) {
            const int32_t l = (by_tracks ? track_buffers[t][i] : out_l[i]) >> 16;
            const int32_t r = (by_tracks ? track_buffers[t + 1u][i] : out_r[i]) >> 16;
            const int32_t wl = expect_l(done + i), wr = expect_r(done + i);
            if ((l != wl || r != wr) && bad++ < 3) {
                test_print("    frame ");
                test_print_int(done + i);
                test_print(": ");
                test_print_int(l);
                test_print(", ");
                test_print_int(r);
                test_print(" (wanted ");
                test_print_int(wl);
                test_print(", ");
                test_print_int(wr);
                test_print(")\n");
            }
        }
        done += n;
    }
    press(JIM_MKEY_STOP, 0);
    return bad == 0;
}

static int32_t silent(uint32_t frame)
{
    (void)frame;
    return 0;
}

/* Linked (track 1's key held, track 2's pressed), the pair records the live sound's left into track 1 and its right
 * into track 2, recorded onto either of them; alone the tape plays them hard left and right; lent to a mixer, each
 * is its own track. Unlinked, a track records the mono sum again. */
static void test_stereo_pair_records_both_sides(void)
{
    start();
    CHECK(note_is("tape.stereo", "none"));
    link_pair(JIM_MKEY_T1, JIM_MKEY_T2, 0);
    CHECK(note_is("tape.stereo", "1-2"));
    CHECK(note_is("tape.track", "1")); /* the first held stays chosen */
    CHECK(note_is("tape.popup", "stereo"));
    CHECK_EQ_I(lent.stereo, 1); /* the tracks service told: a mixer pans them */
    press(JIM_MKEY_T2, 0);      /* track 2 alone: chosen, still linked */
    CHECK(note_is("tape.track", "2"));
    CHECK(note_is("tape.stereo", "1-2"));
    stereo_in = 1;
    pair_len = 1000;
    record(1000); /* onto track 2: the pair */
    CHECK(note_is("tape.takes", "1"));
    press(JIM_MKEY_T1, 0);
    CHECK(note_is("tape.takes", "1"));
    stereo_in = 0;
    CHECK(plays_back_lr(1200, pair_left, pair_right, 0, 0));
    CHECK(plays_back_lr(1200, pair_left, pair_right, 1, 0));
    /* unlinked: the two play in the middle again, each at its own level, and a recording is one track's */
    link_pair(JIM_MKEY_T2, JIM_MKEY_T1, 0);
    CHECK(note_is("tape.stereo", "none"));
    CHECK(note_is("tape.popup", "mono"));
    CHECK_EQ_I(lent.stereo, 0);
    CHECK(plays_back_lr(1200, pair_left, pair_right, 1, 0)); /* the tracks are as they were */
    press(JIM_MKEY_T3, 0);
    stereo_in = 1;
    ramp = 1;
    record(1000); /* track 3: the mono sum of a side and its negative, nothing */
    CHECK(note_is("tape.takes", "1"));
    stereo_in = 0;
    CHECK(plays_back_lr(1200, silent, silent, 1, 2));
}

static int32_t pair_back_left(uint32_t frame)
{
    return frame >= 1u && frame <= 1000u ? faded((int32_t)(1001u - frame), 1000u - frame, 1000u) : 0;
}

static int32_t pair_back_right(uint32_t frame)
{
    return frame >= 1u && frame <= 1000u ? faded(-(int32_t)(1001u - frame), 1000u - frame, 1000u) : 0;
}

/* A pair recorded with the tape running backwards plays back reversed, each side on its own track. */
static void test_stereo_pair_reversed(void)
{
    start();
    link_pair(JIM_MKEY_T1, JIM_MKEY_T2, 0);
    press(JIM_MKEY_PLAY, 0);
    run(1000, 0);
    press(JIM_MKEY_STOP, 0);
    press(JIM_MKEY_PLAY, 1);
    stereo_in = 1;
    record(1000);
    stereo_in = 0;
    press(JIM_MKEY_PLAY, 1);
    press(JIM_MKEY_STOP, 0);
    CHECK(plays_back_lr(1100, pair_back_left, pair_back_right, 1, 0));
    CHECK(plays_back_lr(1100, pair_back_left, pair_back_right, 0, 0));
}

static int32_t pair_doubled_left(uint32_t frame)
{
    return frame < 1000u ? faded((int32_t)(frame + 1u), frame, 1000u) + faded((int32_t)(frame + 1001u), frame, 1000u) : 0;
}

static int32_t pair_doubled_right(uint32_t frame)
{
    return frame < 1000u ? faded(-(int32_t)(frame + 1u), frame, 1000u) + faded(-(int32_t)(frame + 1001u), frame, 1000u)
                         : 0;
}

/* Recording over a pair adds each side to its own. */
static void test_stereo_pair_overdub(void)
{
    start();
    link_pair(JIM_MKEY_T1, JIM_MKEY_T2, 0);
    stereo_in = 1;
    record(1000);
    to_start();
    record(1000);
    stereo_in = 0;
    CHECK(note_is("tape.takes", "1"));
    CHECK(plays_back_lr(1100, pair_doubled_left, pair_doubled_right, 1, 0));
}

/* The edits act on both tracks of a linked pair: split, lift and drop, join, slide, erase; with shift, 5-6. */
static void test_stereo_pair_edits(void)
{
    start();
    link_pair(JIM_MKEY_T3, JIM_MKEY_T4, 1); /* shift: tracks 7 and 8 */
    CHECK(note_is("tape.stereo", "7-8"));
    CHECK(note_is("tape.track", "7"));
    stereo_in = 1;
    record(44100);
    stereo_in = 0;
    to_start();
    send(JIM_EVENT_TURN, 0, 0, 0, 1);
    press(JIM_MKEY_PLAY, 0);
    run(22050 - 8, 0);
    press(JIM_MKEY_STOP, 0);
    run(2000, 0);
    press(JIM_MKEY_SPLIT, 0);
    CHECK(note_is("tape.takes", "2"));
    press(JIM_MKEY_T4, 1); /* track 8 */
    CHECK(note_is("tape.takes", "2"));
    CHECK(note_is("tape.take", "0:00.5-0:01.0"));
    press(JIM_MKEY_LIFT, 0); /* from track 8: the pair's */
    CHECK(note_is("tape.clip", "2"));
    CHECK(note_is("tape.takes", "1"));
    press(JIM_MKEY_T3, 1);
    CHECK(note_is("tape.takes", "1"));
    press(JIM_MKEY_DROP, 0);
    CHECK(note_is("tape.takes", "2"));
    press(JIM_MKEY_T4, 1);
    CHECK(note_is("tape.takes", "2"));
    to_start();
    press(JIM_MKEY_SPLIT, 1); /* shift + split: joined, both */
    CHECK(note_is("tape.takes", "1"));
    press(JIM_MKEY_T3, 1);
    CHECK(note_is("tape.takes", "1"));
    CHECK(note_is("tape.take", "0:00.0-0:01.0"));
    send(JIM_EVENT_TURN, 4, 0, 0, 10); /* shift + blue: both slide */
    CHECK(note_is("tape.take", "none"));
    press(JIM_MKEY_T4, 1);
    CHECK(note_is("tape.take", "none"));
    send(JIM_EVENT_KEY, JIM_MKEY_STOP, 1, 0, 0); /* stop + right: the head to the takes' end, onto them again */
    press(JIM_MKEY_RIGHT, 0);
    send(JIM_EVENT_KEY, JIM_MKEY_STOP, 0, 0, 0);
    CHECK(note_is("tape.take", "0:00.3-0:01.3")); /* 10 64ths of a 120 BPM bar on, both */
    press(JIM_MKEY_T3, 1);
    CHECK(note_is("tape.take", "0:00.3-0:01.3"));
    /* a mono take dropped onto the pair: onto both of its tracks */
    press(JIM_MKEY_T1, 0);
    to_start();
    record(1000);
    to_start();
    press(JIM_MKEY_LIFT, 0);
    CHECK(note_is("tape.clip", "1"));
    press(JIM_MKEY_T4, 1);
    stereo_in = 0;
    press(JIM_MKEY_DROP, 0);
    CHECK(note_is("tape.takes", "2"));
    press(JIM_MKEY_T3, 1);
    CHECK(note_is("tape.takes", "2"));
    erase_tape(); /* the whole tape: the pair's both sides */
    CHECK(note_is("tape.takes", "0"));
    press(JIM_MKEY_T4, 1);
    CHECK(note_is("tape.takes", "0"));
}

/* The links are kept with the settings; another version isn't loaded; the core is told again. */
static void test_stereo_pairs_saved(void)
{
    start();
    link_pair(JIM_MKEY_T3, JIM_MKEY_T4, 0);
    link_pair(JIM_MKEY_T4, JIM_MKEY_T3, 1);
    CHECK(note_is("tape.stereo", "3-4 7-8"));
    uint8_t saved[64];
    const uint32_t n = jim_engine_tape.save(state, saved, sizeof saved);
    CHECK_EQ_I(n, 25);
    const uint16_t version = jim_engine_tape.state_version;
    start();
    CHECK(note_is("tape.stereo", "none"));
    CHECK_EQ_I(jim_engine_tape.load(state, saved, n, version), 0);
    CHECK(note_is("tape.stereo", "3-4 7-8"));
    CHECK_EQ_I(lent.stereo, 0);
    jim_engine_tape.background(state); /* the main loop: the core told */
    CHECK_EQ_I(lent.stereo, 0x0A);
    CHECK_EQ_I(jim_engine_tape.load(state, saved, n, (uint16_t)(version + 1u)), -1); /* another version: not read */
    CHECK_EQ_I(jim_engine_tape.load(state, saved, 24u, version), -1); /* it is 25 bytes */
    CHECK(note_is("tape.stereo", "3-4 7-8"));
    saved[24] = 0xFF;
    CHECK_EQ_I(jim_engine_tape.load(state, saved, n, version), 0);
    CHECK(note_is("tape.stereo", "1-2 3-4 5-6 7-8")); /* bits past the four pairs dropped */
}

/* E191 (the owner: "pops at the start of audio when recording into the tape"): a sound already playing when
 * recording starts or stops (a held note, a steady sine) must not start or end the take with a step. A sine runs into
 * the tape throughout; what is recorded is played back and no sample may jump further from the last than the sine's
 * own steepest step allows. */
static jim_phase sine_phase;
#define SINE_STEP 42949673u /* 441 Hz: a period of 100 samples */
#define SINE_AMP 12000      /* its steepest step: 2 pi 12000 / 100, 754 */

static void run_sine(uint32_t frames, jim_phase step, int32_t amp)
{
    while (frames) {
        const uint32_t n = frames < BLOCK ? frames : BLOCK;
        for (uint32_t i = 0; i < n; i++) {
            in_l[i] = in_r[i] = (q31)((jim_sine_at(sine_phase) >> 16) * amp / 32768) << 16;
            sine_phase += step;
        }
        jim_engine_tape.process(state, in_l, in_r, out_l, out_r, n);
        frames -= n;
    }
}

/* Plays `frames` from the start, silence in, and returns the largest step between two samples from frame `from` on
 * (the motion's fade-in at play, over its first blocks, is left out: what is tested is the take's edges). */
static int32_t largest_step(uint32_t from, uint32_t frames)
{
    to_start();
    press(JIM_MKEY_PLAY, 0);
    int32_t last = 0, most = 0;
    for (uint32_t done = 0; done < frames;) {
        const uint32_t n = frames - done < BLOCK ? frames - done : BLOCK;
        for (uint32_t i = 0; i < n; i++) {
            in_l[i] = in_r[i] = 0;
        }
        jim_engine_tape.process(state, in_l, in_r, out_l, out_r, n);
        for (uint32_t i = 0; i < n; i++) {
            const int32_t v = out_l[i] >> 16, d = v > last ? v - last : last - v;
            if (done + i > from && d > most) {
                most = d;
            }
            last = v;
        }
        done += n;
    }
    press(JIM_MKEY_STOP, 0);
    press(JIM_MKEY_STOP, 0);
    return most;
}

static void test_no_pop_at_the_takes_edges(void)
{
    start();
    sine_phase = 0x40000000u; /* at its peak: the worst place to start */
    /* the head to 1000, the sine already sounding (a held note before recording) */
    press(JIM_MKEY_PLAY, 0);
    run_sine(1000, SINE_STEP, SINE_AMP);
    press(JIM_MKEY_STOP, 0);
    press(JIM_MKEY_STOP, 0);
    run_sine(BLOCK * 16u, SINE_STEP, SINE_AMP); /* at rest */
    /* record + play: from 1000 for 4410 frames (0.1 s), then stop, the sine still sounding */
    send(JIM_EVENT_KEY, JIM_MKEY_REC, 1, 0, 0);
    press(JIM_MKEY_PLAY, 0);
    send(JIM_EVENT_KEY, JIM_MKEY_REC, 0, 0, 0);
    run_sine(4410, SINE_STEP, SINE_AMP);
    press(JIM_MKEY_STOP, 0);
    press(JIM_MKEY_STOP, 0);
    run_sine(BLOCK, SINE_STEP, SINE_AMP);
    CHECK(note_is("tape.takes", "1"));
    const int32_t recorded = largest_step(500, 6000);
    test_print("    recorded take, largest step ");
    test_print_int(recorded);
    test_print("\n");
    CHECK(recorded > 600 && recorded <= 800); /* the sine's own (754), no more */
    /* a punch-in over it while playing, another phase of the sine: the sum's steps, at most twice the sine's */
    to_start();
    press(JIM_MKEY_PLAY, 0);
    sine_phase = 0x20000000u;
    run_sine(2000, SINE_STEP, SINE_AMP);
    send(JIM_EVENT_KEY, JIM_MKEY_REC, 1, 0, 0); /* rec held: punched in at 2000 */
    run_sine(2000, SINE_STEP, SINE_AMP);
    send(JIM_EVENT_KEY, JIM_MKEY_REC, 0, 0, 0); /* let go at 4000 */
    run_sine(1000, SINE_STEP, SINE_AMP);
    press(JIM_MKEY_STOP, 0);
    press(JIM_MKEY_STOP, 0);
    const int32_t punched = largest_step(500, 6000);
    test_print("    punched in and out, largest step ");
    test_print_int(punched);
    test_print("\n");
    CHECK(punched <= 1520);
}

/* ---- E303: the tape longer than the memory, on a storage (the tracks service's song) ----
 *
 * A storage in memory behind the song's requests, as the core's (core/os/src/song.c: tests/test_song.c tests that
 * one over the unit's filesystem): a queue of sixteen, a request carried out after so many main-loop passes, in
 * order. It can be slow, and it can refuse to keep. The tape's big memory here holds six chunks (8.9 s of one
 * track): everything longer goes through the storage. Host only (the storage is 8 MB). */
#if defined(JIM_TEST_HOST)
static void (*check_right)(uint32_t frame, int32_t sample); /* E353: song_run calls it with every right sample too */
#define S_CHUNK 131328u /* a chunk's file: 65,536 samples and 256 peaks */
#define S_CHUNKS 64u
#define S_SLOTS 6u
static uint8_t s_disk[S_CHUNKS][S_CHUNK], s_have[S_CHUNKS], s_table[JIM_SONG_TABLE_MAX];
static uint32_t s_table_bytes, s_keeps, s_fetches, s_commits, s_removed;
/* (the tape's own: its map, table, chunks in use, issue #79's kept peaks (32 KB and a bit a chunk), issue #78's
 * stems (12.4 KB); then its slots) */
static _Alignas(32) uint8_t s_bulk[(JIM_SONG_CHUNKS * 2u + 8192u + JIM_SONG_CHUNKS / 8u + 4096u + 32768u + 256u) +
                                   12544u + S_SLOTS * (S_CHUNK + 16u)];
static jim_tracks_song s_song;
static struct {
    uint8_t op, urgent;
    uint32_t chunk, at, bytes, extra, waited;
} s_q[16];
static uint32_t s_head, s_count;
static uint32_t s_fetch_passes = 17, s_keep_passes = 1; /* E301: 8 KB a pass; a write is one call */
static int s_refuse_keeps;

static int s_ask(uint8_t op, uint32_t chunk, uint32_t at, uint32_t bytes, uint32_t extra)
{
    if (!s_song.ready || s_count >= 16u || at > sizeof s_bulk || bytes > sizeof s_bulk - at) {
        return -1;
    }
    s_q[(s_head + s_count) % 16u] = (__typeof__(s_q[0])){ op, 0, chunk, at, bytes, extra, 0 };
    s_count++;
    s_song.asked++;
    return 0;
}

static int s_fetch(const jim_tracks_service *t, uint32_t chunk, uint32_t at, uint32_t bytes, int urgent)
{
    (void)t;
    (void)urgent;
    return chunk < JIM_SONG_CHUNKS ? s_ask(1, chunk, at, bytes, 0) : -1;
}

static int s_keep(const jim_tracks_service *t, uint32_t chunk, uint32_t at, uint32_t bytes)
{
    (void)t;
    return chunk < JIM_SONG_CHUNKS && bytes <= S_CHUNK ? s_ask(2, chunk, at, bytes, 0) : -1;
}

static int s_commit(const jim_tracks_service *t, uint32_t at, uint32_t bytes, uint32_t used_at)
{
    (void)t;
    return bytes <= sizeof s_table && used_at <= sizeof s_bulk - JIM_SONG_CHUNKS / 8u ? s_ask(3, 0, at, bytes, used_at) : -1;
}

static int s_read_table(const jim_tracks_service *t, uint32_t at, uint32_t max)
{
    (void)t;
    return s_ask(4, 0, at, max, 0);
}

static const jim_tracks_service song_service = { &lent, &s_song, s_fetch, s_keep, s_commit, s_read_table, t_link };

/* The storage's step of a main-loop pass: the head request, once it has waited its passes. */
static void s_step(void)
{
    if (!s_count) {
        return;
    }
    __typeof__(s_q[0]) *r = &s_q[s_head];
    if (++r->waited < (r->op == 1 ? s_fetch_passes : s_keep_passes)) {
        return;
    }
    int32_t result = -1;
    if (r->op == 1) {
        const int there = r->chunk < S_CHUNKS && s_have[r->chunk];
        for (uint32_t i = 0; i < r->bytes; i++) {
            s_bulk[r->at + i] = there && i < S_CHUNK ? s_disk[r->chunk][i] : 0;
        }
        result = there ? (int32_t)r->bytes : 0;
        s_fetches++;
    } else if (r->op == 2) {
        if (!s_refuse_keeps && r->chunk < S_CHUNKS) {
            for (uint32_t i = 0; i < S_CHUNK; i++) {
                s_disk[r->chunk][i] = i < r->bytes ? s_bulk[r->at + i] : 0;
            }
            s_have[r->chunk] = 1;
            result = (int32_t)r->bytes;
            s_keeps++;
        }
    } else if (r->op == 3) {
        if (!s_refuse_keeps) {
            for (uint32_t i = 0; i < r->bytes; i++) {
                s_table[i] = s_bulk[r->at + i];
            }
            s_table_bytes = r->bytes;
            for (uint32_t k = 0; k < S_CHUNKS; k++) { /* what the table doesn't use goes */
                if (s_have[k] && !(s_bulk[r->extra + (k >> 3)] >> (k & 7u) & 1u)) {
                    s_have[k] = 0;
                    s_removed++;
                }
            }
            result = (int32_t)r->bytes;
            s_commits++;
        }
    } else {
        const uint32_t n = s_table_bytes < r->bytes ? s_table_bytes : r->bytes;
        for (uint32_t i = 0; i < n; i++) {
            s_bulk[r->at + i] = s_table[i];
        }
        result = (int32_t)n;
    }
    s_song.result[s_song.done % JIM_SONG_RESULTS] = result;
    s_song.done++;
    s_head = (s_head + 1u) % 16u;
    s_count--;
}

/* A main-loop pass: the tape's background, then the storage's step. */
static void pass(void)
{
    jim_engine_tape.background(state);
    s_step();
}

/* The tape started on the storage as it is (`wipe`: empty), as after a power-on. */
static void song_start(int wipe)
{
    if (wipe) {
        for (uint32_t k = 0; k < S_CHUNKS; k++) {
            s_have[k] = 0;
        }
        s_table_bytes = 0;
    }
    s_keeps = s_fetches = s_commits = s_removed = 0;
    s_head = s_count = 0;
    s_fetch_passes = 17;
    s_keep_passes = 1;
    s_refuse_keeps = 0;
    s_song = (jim_tracks_song){ .ready = 1, .chunks = JIM_SONG_CHUNKS, .chunk_max = JIM_SONG_CHUNK_MAX, .room_kb = 100000 };
    for (unsigned i = 0; i < sizeof state / sizeof state[0]; i++) {
        state[i] = 0;
    }
    for (uint32_t i = 0; i < sizeof s_bulk; i++) {
        s_bulk[i] = 0x5A; /* whatever the memory held: the tape must not count on zeros */
    }
    lent.count = JIM_TAPE_TRACKS;
    lent.stereo = 0;
    lent.lent = 0;
    const jim_module_config config = { .max_frames = BLOCK, .bulk = s_bulk, .bulk_bytes = sizeof s_bulk,
                                       .tracks = &song_service, .storage = use_store,
                                       .history = use_history ? &h_service : 0 };
    steps.made = steps.wiped = 0;
    jim_engine_tape.init(state, &config);
    jim_ui_set_safe((jim_rect){ 0, 0, 320, 160 });
    const jim_event full = { 0, JIM_EVENT_PARAM, 0, 0, 3, Q15_MAX };
    jim_engine_tape.handle_event(state, &full);
    ramp = 1;
    stereo_in = 0;
    check_right = 0;
}

/* `frames` of audio (the ramp in, or silence), a main-loop pass every eight blocks (5.8 ms: the unit's passes are
 * 5 to 8 ms with a screen running, E301). `check`: called with every output sample. */
static uint32_t song_frames; /* frames since the last song_run began counting */
static void song_run(uint32_t frames, int input_on, void (*check)(uint32_t frame, int32_t sample))
{
    uint32_t blocks = 0;
    for (uint32_t done = 0; done < frames;) {
        const uint32_t n = frames - done < BLOCK ? frames - done : BLOCK;
        for (uint32_t i = 0; i < n; i++) {
            input(i, input_on ? ramp++ : 0);
        }
        jim_engine_tape.process(state, in_l, in_r, out_l, out_r, n);
        for (uint32_t i = 0; check && i < n; i++) {
            check(song_frames + i, out_l[i] >> 16);
        }
        for (uint32_t i = 0; check && check_right && i < n; i++) {
            check_right(song_frames + i, out_r[i] >> 16);
        }
        song_frames += n;
        done += n;
        if (++blocks % 8u == 0) {
            pass();
        }
    }
}

/* The tape at rest until the storage has nothing more to do: `passes` passes with nothing waiting. */
static void song_settle(void)
{
    for (uint32_t quiet = 0, n = 0; quiet < 300u && n < 200000u; n++) {
        song_run(BLOCK, 0, 0);
        pass();
        quiet = s_count ? 0u : quiet + 1u;
    }
}

static void song_record(uint32_t frames)
{
    send(JIM_EVENT_KEY, JIM_MKEY_REC, 1, 0, 0);
    press(JIM_MKEY_PLAY, 0);
    send(JIM_EVENT_KEY, JIM_MKEY_REC, 0, 0, 0);
    song_run(frames, 1, 0);
    press(JIM_MKEY_STOP, 0);
    press(JIM_MKEY_STOP, 0); /* at once */
}

/* What plays: counted by the checks below. */
#define RAMP_UP 512u /* the first frames after play: the head's signal rises with the tape's motion (not checked) */
static struct {
    uint32_t len, first, wrong, silent, right, loop, seen;
    int32_t last;
} heard;

/* The first take's sample at tape position p: the ramp from `first`, faded at the take's two ends. */
static int32_t take_at_pos(uint32_t p)
{
    return p < heard.len ? faded((int32_t)((heard.first + p) & 0x3FFFu), p, heard.len) : 0;
}

/* Playing from the tape's start (round the loop, if `heard.loop`): every sample is the take's. */
static void check_from_start(uint32_t frame, int32_t sample)
{
    const int32_t want = take_at_pos(heard.loop ? frame % heard.loop : frame);
    if (frame < RAMP_UP) {
        return;
    }
    heard.right += sample == want;
    if (sample != want && heard.wrong++ < 3u) {
        test_print("    frame ");
        test_print_int(frame);
        test_print(": ");
        test_print_int(sample);
        test_print(" (wanted ");
        test_print_int(want);
        test_print(")\n");
    }
}

/* Playing from anywhere: every sample is silence or the ramp's next (the take is one rising count: `last` + 1, or
 * - 1 backwards), never anything else. */
static int heard_step;
static void check_ramp(uint32_t frame, int32_t sample)
{
    (void)frame;
    if (heard.seen++ < RAMP_UP) {
        heard.last = -1;
        return;
    }
    if (sample == 0 && heard.last != 0x3FFF && heard.last != 1) {
        heard.silent++;
    } else if (heard.last >= 0 && sample != ((heard.last + heard_step) & 0x3FFF) && heard.last != 0) {
        if (heard.wrong++ < 3u) {
            test_print("    after ");
            test_print_int(heard.last);
            test_print(": ");
            test_print_int(sample);
            test_print("\n");
        }
    } else {
        heard.right++;
    }
    heard.last = sample;
}

static void play_from_start(uint32_t frames)
{
    to_start();
    song_settle();
    heard.wrong = heard.right = heard.silent = 0;
    song_frames = 0;
    press(JIM_MKEY_PLAY, 0);
    song_run(frames, 0, check_from_start);
    press(JIM_MKEY_STOP, 0);
    press(JIM_MKEY_STOP, 0);
}

/* Issue #80, with a song: 2 s recorded (chunks 0 and 1), erased, kept; recorded again, it goes to chunks 0 and 1 (not
 * 1 to 3: the pool's top came down once the storage had the erase), and plays back as recorded. */
static void test_song_erased_room_recorded_again(void)
{
    song_start(1);
    song_settle();
    song_record(2u * 44100u);
    song_settle();
    erase_tape();
    song_settle(); /* the erase kept, then the reclaim */
    to_start();
    heard.first = (uint32_t)ramp;
    heard.len = 2u * 44100u;
    heard.loop = 0;
    song_record(heard.len);
    song_settle();
    CHECK(s_have[0] && s_have[1]);
    CHECK(!s_have[2] && !s_have[3]);
    play_from_start(heard.len + 100u);
    CHECK_EQ_I(heard.wrong, 0);
    CHECK(heard.right > heard.len - RAMP_UP - 200u);
}

static void step_gone(uint32_t id)
{
    const jim_event e = { 0, JIM_EVENT_HISTORY_GONE, 0, 0, 0, (q15)(uint16_t)id };
    jim_engine_tape.handle_event(state, &e);
}

/* Issue #127, with a song: what a kept step puts back stays on the storage. 2 s recorded (chunks 0 and 1) and undone:
 * it can be done again, so the chunks stay; once it leaves the history they go. Recorded again, done again and erased (not a step, the steps wiped: the owner,
 * 2026-12-20), they leave the storage. */
static void test_song_history_keeps_its_files(void)
{
    use_history = 1;
    song_start(1);
    song_settle();
    song_record(2u * 44100u);
    song_settle();
    CHECK(step_is(0, "record 1"));
    undo_step(steps.id[0], 1);
    song_settle();
    CHECK(s_have[0] && s_have[1]); /* the undone take's: kept for the step */
    step_gone(steps.id[0]);
    song_settle();
    CHECK(!s_have[0] && !s_have[1]); /* the step left the history: they go */
    to_start();
    song_record(2u * 44100u);
    song_settle();
    CHECK(step_is(1, "record 1"));
    undo_step(steps.id[1], 1);
    undo_step(steps.id[1], 0);
    song_settle();
    CHECK(note_is("tape.takes", "1"));
    CHECK(s_have[0]);
    const unsigned wiped = steps.wiped; /* the song read: begun again, nothing to wipe */
    erase_tape();
    song_settle();
    CHECK_EQ_I(steps.wiped, wiped + 1u);
    CHECK_EQ_I(steps.made, 2);
    CHECK(!s_have[0] && !s_have[1]);
    use_history = 0;
}

/* Issue #79: a take whose chunks are out of the window is drawn from its kept peaks, not as a thin band: 20 s
 * recorded through a memory of six chunks, back at the start (chunk 0 away) its lane is drawn about as when chunk 0 is
 * here again (the kept peaks are coarser: within a quarter). */
static unsigned track1_lit(void)
{
    for (uint32_t i = 0; i < 320u * 160u; i++) {
        pixels[i] = 0;
    }
    (void)note("tape.time"); /* drawn */
    const jim_rgb565 colour = jim_ui_track_colour(0);
    unsigned n = 0;
    for (uint32_t i = 0; i < 320u * 160u; i++) {
        n += pixels[i] == colour;
    }
    return n;
}

static void test_song_peaks_out_of_the_window(void)
{
    song_start(1);
    song_settle();
    song_record(20u * 44100u);
    song_settle();
    const uint32_t fetched = s_fetches;
    to_start();
    const unsigned away = track1_lit();
    song_settle(); /* chunk 0 and those after it fetched for the head */
    const unsigned here = track1_lit();
    CHECK(s_fetches > fetched); /* it was away */
    CHECK(here > 200u);
    CHECK(away * 4u >= here * 3u && away <= here + here / 4u);
}

/* Twenty seconds recorded through a memory of nine: every chunk reaches the storage as it fills, then the table;
 * back at the start it plays, sample for sample; wound on to somewhere in the middle, it is there; and after a
 * restart (the module started again on the same storage, its memory full of something else) the tape is as it was. */

/* Issue #78: a take longer than the memory bounced: every chunk fetched for it, while the tape stands. */
static int32_t song_take(unsigned track, uint32_t i)
{
    return track == 0u ? take_at_pos(i) : 0;
}

static void test_song_stems(void)
{
    f_reset();
    use_store = &f_store;
    song_start(1);
    use_store = 0;
    song_settle();
    heard.first = 1;
    heard.len = 20u * 44100u;
    heard.loop = 0;
    song_record(heard.len);
    song_settle();
    f_expect = song_take;
    f.take_most = 8192u;
    stems_go();
    for (uint32_t i = 0; i < 400000u && stems_shown() != SHOWN_DONE; i++) {
        song_run(BLOCK, 0, 0);
        pass();
    }
    CHECK_EQ_I(stems_shown(), SHOWN_DONE);
    CHECK_EQ_I(f.wrong, 0);
    CHECK_EQ_I(f.whole[0], 20u * 44100u);
    CHECK(f.nonzero > 19u * 44100u);
}

static void test_song_longer_than_the_memory(void)
{
    song_start(1);
    CHECK(note_is("tape.say", "loading"));
    song_settle();
    CHECK(note_is("tape.say", "none"));
    heard.first = 1;
    heard.len = 20u * 44100u;
    heard.loop = 0;
    song_record(heard.len);
    CHECK(note_is("tape.say", "none"));
    CHECK(note_is("tape.takes", "1"));
    song_settle();
    CHECK_EQ_I(s_keeps, 14); /* 882,000 samples: thirteen whole chunks and the last */
    CHECK(s_commits >= 1u && s_table_bytes > 5000u);
    for (uint32_t k = 0; k < 14u; k++) {
        CHECK(s_have[k]);
    }
    CHECK(!s_have[14]);
    play_from_start(12u * 44100u); /* further than the memory holds: fetched ahead of the head */
    CHECK_EQ_I(heard.wrong, 0);
    CHECK_EQ_I(heard.right, 12u * 44100u - RAMP_UP);
    /* fast forward (eight times: faster than any storage: silence, never wrong sound), then play where it stopped */
    heard.last = -1;
    heard_step = 1;
    heard.wrong = heard.right = heard.silent = heard.seen = 0;
    send(JIM_EVENT_KEY, JIM_MKEY_RIGHT, 1, 0, 0);
    song_run(22050u, 0, 0);
    send(JIM_EVENT_KEY, JIM_MKEY_RIGHT, 0, 0, 0);
    song_settle();
    press(JIM_MKEY_PLAY, 0);
    song_run(2u * 44100u, 0, check_ramp);
    press(JIM_MKEY_STOP, 0);
    press(JIM_MKEY_STOP, 0);
    CHECK_EQ_I(heard.wrong, 0);
    CHECK_EQ_I(heard.silent, 0);
    CHECK(heard.right >= 2u * 44100u - RAMP_UP - 8u);
    /* a restart */
    song_settle();
    const uint32_t commits = s_commits;
    song_start(0);
    CHECK(note_is("tape.takes", "0")); /* not read yet */
    song_settle();
    CHECK(note_is("tape.takes", "1"));
    CHECK(note_is("tape.say", "none"));
    heard.first = 1;
    play_from_start(12u * 44100u);
    CHECK_EQ_I(heard.wrong, 0);
    CHECK_EQ_I(heard.right, 12u * 44100u - RAMP_UP);
    song_settle();
    CHECK_EQ_I(s_commits, 0); /* nothing changed: nothing written */
    (void)commits;
    CHECK_EQ_I(s_keeps, 0);
}

/* An overdub across chunks: the old take read through the window while the new one fills the pool's next chunks;
 * what plays is the two added, exactly; the old take's chunks, no longer used, leave the storage after the table. */
static uint32_t dub_first;
static int32_t dubbed(uint32_t p)
{
    const uint32_t len = 4u * 44100u;
    return p < len ? faded((int32_t)((1u + p) & 0x3FFFu), p, len) + faded((int32_t)((dub_first + p) & 0x3FFFu), p, len) : 0;
}

static void check_dubbed(uint32_t frame, int32_t sample)
{
    const int32_t want = dubbed(frame);
    heard.right += frame >= RAMP_UP && sample == want;
    heard.wrong += frame >= RAMP_UP && sample != want;
}

static void test_song_overdub_across_chunks(void)
{
    song_start(1);
    song_settle();
    song_record(4u * 44100u);
    to_start();
    song_settle();
    dub_first = (uint32_t)ramp;
    song_record(4u * 44100u);
    CHECK(note_is("tape.say", "none"));
    CHECK(note_is("tape.takes", "1"));
    to_start();
    song_settle();
    heard.wrong = heard.right = 0;
    song_frames = 0;
    press(JIM_MKEY_PLAY, 0);
    song_run(5u * 44100u, 0, check_dubbed);
    press(JIM_MKEY_STOP, 0);
    press(JIM_MKEY_STOP, 0);
    CHECK_EQ_I(heard.wrong, 0);
    song_settle();
    CHECK(!s_have[0] && !s_have[1]); /* the first take's whole chunks: nothing plays them now */
    CHECK(s_have[3] && s_have[4]);
    CHECK(s_removed >= 2u);
    /* and after a restart the overdub is what is there */
    song_start(0);
    song_settle();
    to_start();
    song_settle();
    heard.wrong = heard.right = 0;
    song_frames = 0;
    press(JIM_MKEY_PLAY, 0);
    song_run(5u * 44100u, 0, check_dubbed);
    press(JIM_MKEY_STOP, 0);
    press(JIM_MKEY_STOP, 0);
    CHECK_EQ_I(heard.wrong, 0);
    CHECK_EQ_I(heard.right, 5u * 44100u - RAMP_UP);
}

/* A loop longer than the memory (twelve seconds through nine): round it three times, every sample the take's, the
 * loop's start fetched again before the head comes back to it. And backwards across the chunks' edges. */
static void test_song_loop_and_reverse(void)
{
    song_start(1);
    song_settle();
    heard.first = 1;
    heard.len = 14u * 44100u;
    song_record(heard.len);
    song_settle();
    uint8_t settings[25] = { 0 };
    CHECK_EQ_I(jim_engine_tape.save(state, settings, sizeof settings), 25);
    const uint32_t loop_end = 12u * 44100u;
    settings[12] = settings[13] = 1; /* the loop on, set: 0 to 12 s */
    settings[16] = settings[17] = settings[18] = settings[19] = 0;
    settings[20] = (uint8_t)loop_end, settings[21] = (uint8_t)(loop_end >> 8), settings[22] = (uint8_t)(loop_end >> 16);
    settings[23] = 0;
    CHECK_EQ_I(jim_engine_tape.load(state, settings, sizeof settings, jim_engine_tape.state_version), 0);
    heard.loop = loop_end;
    play_from_start(3u * loop_end + 1000u);
    CHECK_EQ_I(heard.wrong, 0);
    CHECK_EQ_I(heard.right, 3u * loop_end + 1000u - RAMP_UP);
    heard.loop = 0;
    settings[12] = 0;
    CHECK_EQ_I(jim_engine_tape.load(state, settings, sizeof settings, jim_engine_tape.state_version), 0);
    /* backwards from the take's end, across nine chunk edges */
    send(JIM_EVENT_KEY, JIM_MKEY_STOP, 1, 0, 0);
    press(JIM_MKEY_RIGHT, 0);
    send(JIM_EVENT_KEY, JIM_MKEY_STOP, 0, 0, 0);
    song_settle();
    heard.last = -1;
    heard_step = -1;
    heard.wrong = heard.right = heard.silent = heard.seen = 0;
    press(JIM_MKEY_PLAY, 1); /* shift + play: the other way */
    song_run(13u * 44100u, 0, check_ramp);
    press(JIM_MKEY_STOP, 0);
    press(JIM_MKEY_STOP, 0);
    CHECK_EQ_I(heard.wrong, 0); /* (the take's faded end is within the frames not checked) */
    CHECK_EQ_I(heard.silent, 0);
    CHECK(heard.right >= 13u * 44100u - RAMP_UP - 8u);
    press(JIM_MKEY_PLAY, 1); /* forwards again */
    press(JIM_MKEY_STOP, 0);
    press(JIM_MKEY_STOP, 0);
}

/* A take lifted and dropped further on (table edits only: no sound moves): it plays there, from the same chunks;
 * kept across a restart with the clipboard. */
static void check_moved(uint32_t frame, int32_t sample)
{
    const uint32_t at = 5u * 44100u;
    const int32_t want = frame >= at ? take_at_pos(frame - at) : 0;
    heard.right += sample == want;
    heard.wrong += sample != want;
}

static void test_song_lift_and_drop(void)
{
    song_start(1);
    song_settle();
    heard.first = 1;
    heard.len = 4u * 44100u;
    heard.loop = 0;
    song_record(heard.len);
    to_start();
    song_settle();
    press(JIM_MKEY_LIFT, 0);
    CHECK(note_is("tape.takes", "0"));
    press(JIM_MKEY_PLAY, 0);
    song_run(5u * 44100u, 0, 0); /* on to 5 s */
    press(JIM_MKEY_STOP, 0);
    press(JIM_MKEY_STOP, 0);
    press(JIM_MKEY_DROP, 0);
    CHECK(note_is("tape.takes", "1"));
    song_settle();
    for (int again = 0; again < 2; again++) {
        to_start();
        song_settle();
        heard.wrong = heard.right = 0;
        song_frames = 0;
        press(JIM_MKEY_PLAY, 0);
        song_run(10u * 44100u, 0, check_moved);
        press(JIM_MKEY_STOP, 0);
        press(JIM_MKEY_STOP, 0);
        CHECK_EQ_I(heard.wrong, 0);
        CHECK(note_is("tape.clip", "1"));
        song_settle();
        if (!again) {
            song_start(0); /* a restart */
            song_settle();
        }
    }
    CHECK(s_have[0] && s_have[1] && s_have[2]);
}

/* E353: a stereo pair through the window: twelve seconds of both sides interleaved (24 s of the pool, through a
 * memory of nine) reach the storage, and after a restart (linked again, as its settings would) the two play back,
 * each side sample for sample. */
static uint32_t right_wrong, right_right;
static void check_right_from_start(uint32_t frame, int32_t sample)
{
    const int32_t want = frame < heard.len ? faded(-(int32_t)((heard.first + frame) & 0x3FFFu), frame, heard.len) : 0;
    if (frame >= RAMP_UP) {
        right_right += sample == want;
        right_wrong += sample != want;
    }
}

static void test_song_stereo_pair(void)
{
    song_start(1);
    song_settle();
    link_pair(JIM_MKEY_T1, JIM_MKEY_T2, 0);
    stereo_in = 1;
    heard.first = 1;
    heard.len = 12u * 44100u;
    heard.loop = 0;
    song_record(heard.len);
    stereo_in = 0;
    song_settle();
    CHECK(s_commits >= 1u);
    for (int again = 0; again < 2; again++) {
        right_wrong = right_right = 0;
        check_right = check_right_from_start;
        play_from_start(heard.len + 1000u);
        check_right = 0;
        CHECK_EQ_I(heard.wrong, 0);
        CHECK_EQ_I(heard.right, heard.len + 1000u - RAMP_UP);
        CHECK_EQ_I(right_wrong, 0);
        CHECK_EQ_I(right_right, heard.len + 1000u - RAMP_UP);
        if (!again) {
            song_start(0); /* a restart: the table read back, with its wide segments */
            song_settle();
            link_pair(JIM_MKEY_T1, JIM_MKEY_T2, 0);
        }
    }
}

/* A slow storage (a chunk takes 0.9 s to come): played at once after a jump, the tape is silent where the
 * chunk isn't here yet, then right: never wrong sound. Recording over a place whose sound isn't here waits for it
 * ("storage slow") and loses nothing of what was there. */
static void check_right_or_silent(uint32_t frame, int32_t sample)
{
    const int32_t want = take_at_pos(frame);
    if (frame < RAMP_UP) {
        return;
    }
    if (sample == want) {
        heard.right++;
    } else if (sample == 0) {
        heard.silent++;
    } else {
        heard.wrong++;
    }
}

static void test_song_slow_storage(void)
{
    song_start(1);
    song_settle();
    heard.first = 1;
    heard.len = 12u * 44100u;
    heard.loop = 0;
    song_record(heard.len);
    song_settle(); /* at the take's end: its start has left the memory */
    s_fetch_passes = 150; /* 0.9 s a chunk */
    to_start();
    heard.wrong = heard.right = heard.silent = 0;
    song_frames = 0;
    press(JIM_MKEY_PLAY, 0);
    song_run(6u * 44100u, 0, check_right_or_silent);
    press(JIM_MKEY_STOP, 0);
    press(JIM_MKEY_STOP, 0);
    CHECK_EQ_I(heard.wrong, 0);
    CHECK(heard.silent > 30000u); /* it waited */
    CHECK(heard.right > 44100u);  /* and it came */
    /* record at once at the far end's start: nothing is written until what is under the head is here */
    song_settle();
    send(JIM_EVENT_KEY, JIM_MKEY_STOP, 1, 0, 0);
    press(JIM_MKEY_RIGHT, 0);
    send(JIM_EVENT_KEY, JIM_MKEY_STOP, 0, 0, 0);
    song_settle();
    to_start(); /* the start has left the memory again */
    send(JIM_EVENT_KEY, JIM_MKEY_REC, 1, 0, 0);
    press(JIM_MKEY_PLAY, 0);
    send(JIM_EVENT_KEY, JIM_MKEY_REC, 0, 0, 0);
    song_run(BLOCK, 0, 0);
    CHECK(note_is("tape.say", "storage slow"));
    press(JIM_MKEY_STOP, 0);
    press(JIM_MKEY_STOP, 0);
    s_fetch_passes = 17;
    CHECK(note_is("tape.takes", "1"));
    play_from_start(4u * 44100u); /* the take is as it was */
    CHECK_EQ_I(heard.wrong, 0);
}

/* A storage that takes nothing (full, or failing): recording goes on into the memory until it has no chunk left
 * that could be given up, then ends with the warning; what was recorded plays, and reaches the storage when it takes
 * chunks again. */
static void test_song_storage_refuses(void)
{
    song_start(1);
    song_settle();
    s_refuse_keeps = 1;
    heard.first = 1;
    heard.loop = 0;
    send(JIM_EVENT_KEY, JIM_MKEY_REC, 1, 0, 0);
    press(JIM_MKEY_PLAY, 0);
    send(JIM_EVENT_KEY, JIM_MKEY_REC, 0, 0, 0);
    song_run(12u * 44100u, 1, 0); /* more than the memory's nine seconds */
    CHECK(note_is("tape.say", "storage full"));
    CHECK(note_is("tape.transport", "play")); /* the recording ended; the tape runs on */
    press(JIM_MKEY_STOP, 0);
    press(JIM_MKEY_STOP, 0);
    CHECK(note_is("tape.takes", "1"));
    CHECK_EQ_I(s_keeps, 0);
    CHECK_EQ_I(s_commits, 0); /* never a table naming chunks the storage hasn't */
    const char *span = note("tape.take");
    (void)span;
    /* what the memory holds plays: the take's start, exactly, for as long as it is (six chunks: 8.9 s at most) */
    heard.len = 0xFFFFFFFFu; /* (no faded end to predict: only the start is checked) */
    to_start();
    for (uint32_t n = 0; n < 2000u; n++) {
        song_run(BLOCK, 0, 0);
        pass();
    }
    heard.wrong = heard.right = 0;
    song_frames = 0;
    press(JIM_MKEY_PLAY, 0);
    song_run(5u * 44100u, 0, check_from_start);
    press(JIM_MKEY_STOP, 0);
    press(JIM_MKEY_STOP, 0);
    CHECK_EQ_I(heard.wrong, 0);
    s_refuse_keeps = 0; /* room again: it is kept, then the table */
    for (uint32_t n = 0; n < 4000u; n++) {
        song_run(BLOCK, 0, 0);
        pass();
    }
    CHECK(s_keeps >= 5u);
    CHECK_EQ_I(s_commits, 1);
    CHECK(note_is("tape.say", "none"));
}
#endif

int main(void)
{
    test_print("test_tape\n");
    RUN(test_records_and_plays_back);
    RUN(test_reverse_recording_plays_reversed);
    RUN(test_overdub_adds);
    RUN(test_rec_arm_by_hand);
    RUN(test_edits);
    RUN(test_erased_room_recorded_again);
    RUN(test_reclaim_keeps_what_is_used);
    RUN(test_loop_recording);
    RUN(test_punch_in);
    RUN(test_loop_snaps_to_bars);
    RUN(test_shift_arrows_and_stop_twice);
    RUN(test_punch_round_the_loop);
    RUN(test_settings);
    RUN(test_stems_bounced);
    RUN(test_stems_stopped);
    RUN(test_erase_tape);
    RUN(test_history_takes);
    RUN(test_history_speed_and_slide);
    RUN(test_history_keeps_its_sound);
    RUN(test_tracks_and_zoom);
    RUN(test_bounce_meter);
    RUN(test_cue);
    RUN(test_reversed_round_the_start);
    RUN(test_region_lift);
    RUN(test_lift_all_tracks);
    RUN(test_stopped_is_silent);
    RUN(test_still);
    RUN(test_stop_runs_down);
    RUN(test_count_in);
    RUN(test_count_in_follows_the_clock);
    RUN(test_no_count_in_while_playing);
    RUN(test_rec_and_a_key);
    RUN(test_settings_saved);
    RUN(test_scrub_flywheel);
    RUN(test_speed_semitones);
    RUN(test_gain_shown);
    RUN(test_tracks_sum_to_process);
    RUN(test_no_pop_at_the_takes_edges);
    RUN(test_stereo_pair_records_both_sides);
    RUN(test_stereo_pair_reversed);
    RUN(test_stereo_pair_overdub);
    RUN(test_stereo_pair_edits);
    RUN(test_stereo_pairs_saved);
#if defined(JIM_TEST_HOST)
    RUN(test_song_longer_than_the_memory);
    RUN(test_song_stems);
    RUN(test_song_erased_room_recorded_again);
    RUN(test_song_history_keeps_its_files);
    RUN(test_song_peaks_out_of_the_window);
    RUN(test_song_overdub_across_chunks);
    RUN(test_song_loop_and_reverse);
    RUN(test_song_lift_and_drop);
    RUN(test_song_stereo_pair);
    RUN(test_song_slow_storage);
    RUN(test_song_storage_refuses);
#endif
    return test_summary();
}
