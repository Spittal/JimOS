/*
 * The drum sampler (M5, docs/plans/m5-sampler.md): a recording cut into 24 parts, each key its own; the per-key
 * controls (pitch, in and out, direction, play mode, level); cut at hits and its page (E162); the zoom (E162); save and
 * load; the screen; and a golden hash
 * of a session (recording included) the same at every block size.
 *
 * The golden hash is the same on the Mac and in the Blackfin simulator. If you change the sound on purpose, render
 * it and listen first, then update GOLDEN and say why in the commit message.
 */
#include "jim/engines/drumsampler.h"
#include "jim/dsp/osc_sine.h"
#include "jim/dsp/sample.h"
#include "jim/gfx.h"
#include "jim/ui.h"
#include "support/test.h"

#define GOLDEN 0x682d0fa9u
#define NOTE(k) ((uint8_t)(JIM_DRUMSAMPLER_NOTE_BASE + (k)))

static uint64_t state[256];
#define BUDGET 1120u /* the drum source's fast share (docs/memory.md; core/os/src/memory.c, JIM_MEM_DRUM) */
static uint64_t bulk[(JIM_DRUMSAMPLER_CAPACITY * 2u + 8192u) / 8u];

#define LONG 48000u
static q31 out_l[LONG], out_r[LONG], in[LONG];

static void fresh_with(uint32_t bulk_bytes)
{
    for (uint32_t i = 0; i < sizeof state / sizeof state[0]; i++) {
        state[i] = 0;
    }
    jim_module_config config = { .max_frames = 64, .bulk = bulk_bytes ? bulk : 0, .bulk_bytes = bulk_bytes };
    jim_engine_drumsampler.init(state, &config);
}

static void fresh(void)
{
    CHECK(jim_engine_drumsampler.bulk_size <= sizeof bulk);
    CHECK(jim_engine_drumsampler.state_size <= sizeof state);
    CHECK(jim_engine_drumsampler.state_size <= BUDGET);
    fresh_with(jim_engine_drumsampler.bulk_size);
}

static void send(uint8_t type, uint8_t note, uint8_t velocity, uint8_t param, q15 value)
{
    jim_event e = { .type = type, .note = note, .velocity = velocity, .param = param, .value = value };
    jim_engine_drumsampler.handle_event(state, &e);
}

static void run_at(uint32_t from, uint32_t frames, const q31 *input)
{
    for (uint32_t done = 0; done < frames; done += 64u) {
        uint32_t n = frames - done < 64u ? frames - done : 64u;
        const q31 *i = input ? input + from + done : 0;
        jim_engine_drumsampler.process(state, i, i, out_l + from + done, out_r + from + done, n);
    }
}

static void run(uint32_t frames)
{
    run_at(0, frames, 0);
}

static void record(uint32_t frames)
{
    send(JIM_EVENT_KEY, 0, 1, JIM_MKEY_MIC, 0);
    send(JIM_EVENT_NOTE_ON, NOTE(0), 100, 0, 0);
    run_at(0, frames, in);
    send(JIM_EVENT_NOTE_OFF, NOTE(0), 0, 0, 0);
}

/* 24 steps: step k is the constant (k + 1) x 2^24 for 1000 frames, so a part's level says which it is. */
static void steps_input(void)
{
    for (uint32_t n = 0; n < LONG; n++) {
        in[n] = n < 24000u ? (q31)((n / 1000u + 1u) << 24) : 0;
    }
}

static int32_t peak(uint32_t from, uint32_t to)
{
    int32_t most = 0;
    for (uint32_t n = from; n < to; n++) {
        int32_t a = out_l[n] < 0 ? -out_l[n] : out_l[n];
        most = a > most ? a : most;
    }
    return most;
}

static void test_descriptor(void)
{
    const jim_module *m = &jim_engine_drumsampler;
    CHECK_EQ_I(m->abi_version, JIM_MODULE_ABI_VERSION);
    CHECK_EQ_I(m->kind, JIM_MODULE_DRUM);
    CHECK_EQ_I(m->kind, JIM_MODULE_DRUM); /* the drum channel's: T2 is the dynamic envelope (E163) */
    CHECK_EQ_I(m->keys, JIM_MKEY_BIT(JIM_MKEY_MIC));
    CHECK_EQ_I(m->endless, 0xFF);
    CHECK(m->bulk_size >= JIM_DRUMSAMPLER_CAPACITY * 2u);
    for (unsigned p = 0; p < JIM_PARAM_COUNT; p++) {
        CHECK(m->params[p].name != 0);
    }
}

/* A recording is cut into 24 equal parts; each key plays its own, at its level. */
static void test_cut_in_24(void)
{
    fresh();
    steps_input();
    record(24000);
    CHECK_EQ_I(jim_drumsampler_length(state), 24000);
    CHECK_EQ_I(jim_drumsampler_page(state), JIM_DRUMSAMPLER_PAGE_KIT);
    for (unsigned k = 0; k < 24; k++) {
        const jim_drumsampler_part p = jim_drumsampler_part_of(state, k);
        CHECK_EQ_I(p.start, (int32_t)(1000 * k));
        CHECK_EQ_I(p.end, (int32_t)(1000 * (k + 1)));
    }
    int32_t last = 0;
    for (unsigned k = 0; k < 24; k += 5) { /* louder key by key */
        send(JIM_EVENT_NOTE_ON, NOTE(k), 127, 0, 0);
        run(2000);
        const int32_t level = peak(100, 900);
        CHECK(level > last);
        last = level;
        CHECK_EQ_I(peak(1000, 2000), 0); /* each part is 1000 frames: then silence */
        CHECK_EQ_I(jim_drumsampler_voices_sounding(state), 0);
    }
    CHECK_EQ_I(jim_drumsampler_current_key(state), 20);
}

/* The modes: to the end ignores the key's release; gate stops soon after it; loop keeps going while held. */
static void test_modes(void)
{
    fresh();
    steps_input();
    record(24000);
    send(JIM_EVENT_NOTE_ON, NOTE(3), 127, 0, 0);
    send(JIM_EVENT_NOTE_OFF, NOTE(3), 0, 0, 0);
    run(900);
    CHECK(peak(800, 900) > 0); /* rang on */
    run(2000);
    send(JIM_EVENT_TURN, 0, 0, JIM_DRUMSAMPLER_MODE, 1); /* gate */
    CHECK_EQ_I(jim_drumsampler_part_of(state, 3).mode, JIM_DRUMSAMPLER_GATE);
    send(JIM_EVENT_NOTE_ON, NOTE(3), 127, 0, 0);
    run_at(0, 200, 0);
    send(JIM_EVENT_NOTE_OFF, NOTE(3), 0, 0, 0);
    run_at(200, 700, 0);
    CHECK(peak(0, 200) > 0);
    CHECK_EQ_I(peak(700, 900), 0); /* 10 ms after the release: silent */
    send(JIM_EVENT_TURN, 0, 0, JIM_DRUMSAMPLER_MODE, 5); /* loop (clamped) */
    CHECK_EQ_I(jim_drumsampler_part_of(state, 3).mode, JIM_DRUMSAMPLER_LOOP);
    send(JIM_EVENT_NOTE_ON, NOTE(3), 127, 0, 0);
    run(10000);
    CHECK(peak(9000, 10000) > 0);
    CHECK_EQ_I(jim_drumsampler_voices_sounding(state), 1);
    send(JIM_EVENT_NOTE_OFF, NOTE(3), 0, 0, 0);
    run(1000);
    CHECK_EQ_I(jim_drumsampler_voices_sounding(state), 0);
}

/* A key's controls: in and out move by 1/256 (shift: 1/8192) of the recording; pitch an octave up plays its part in
 * half the time; backwards plays it from its out point; the level scales it. */
static void test_controls(void)
{
    fresh();
    steps_input();
    record(24000);
    send(JIM_EVENT_NOTE_ON, NOTE(1), 1, 0, 0); /* select key 1, quietly */
    run(2000);
    send(JIM_EVENT_TURN, 0, 0, JIM_DRUMSAMPLER_IN, 2);
    send(JIM_EVENT_TURN, 0, 0, JIM_DRUMSAMPLER_IN_FINE, 3);
    send(JIM_EVENT_TURN, 0, 0, JIM_DRUMSAMPLER_OUT, 10);
    jim_drumsampler_part p = jim_drumsampler_part_of(state, 1);
    CHECK_EQ_I(p.start, 1000 + 2 * (24000 >> 8) + 3 * (24000 >> 13));
    CHECK_EQ_I(p.end, 2000 + 10 * (24000 >> 8));
    send(JIM_EVENT_TURN, 0, 0, JIM_DRUMSAMPLER_OUT, -1000);
    CHECK_EQ_I(jim_drumsampler_part_of(state, 1).end, jim_drumsampler_part_of(state, 1).start + 32);
    /* pitch: key 5's 1000 frames an octave up last 500 */
    send(JIM_EVENT_NOTE_ON, NOTE(5), 1, 0, 0);
    run(2000);
    send(JIM_EVENT_TURN, 0, 0, JIM_DRUMSAMPLER_PITCH, 12);
    CHECK_EQ_I(jim_drumsampler_part_of(state, 5).pitch, 12);
    send(JIM_EVENT_NOTE_ON, NOTE(5), 127, 0, 0);
    run(1000);
    CHECK(peak(300, 400) > 0);
    CHECK_EQ_I(peak(510, 1000), 0);
    /* backwards: key 0's part on a recording of 0..1000 rising: from loud to quiet */
    for (uint32_t n = 0; n < 2000; n++) {
        in[n] = (q31)(n << 18);
    }
    record(24000);
    send(JIM_EVENT_NOTE_ON, NOTE(0), 1, 0, 0);
    run(1500);
    send(JIM_EVENT_TURN, 0, 0, JIM_DRUMSAMPLER_DIRECTION, 1);
    CHECK_EQ_I(jim_drumsampler_part_of(state, 0).reverse, 1);
    send(JIM_EVENT_NOTE_ON, NOTE(0), 127, 0, 0);
    run(1000);
    CHECK(out_l[100] > out_l[800]);
    /* level: 50% is half */
    send(JIM_EVENT_TURN, 0, 0, JIM_DRUMSAMPLER_DIRECTION, -1);
    send(JIM_EVENT_NOTE_ON, NOTE(0), 127, 0, 0);
    run(1000);
    const int32_t full = out_l[500];
    send(JIM_EVENT_TURN, 0, 0, JIM_DRUMSAMPLER_LEVEL, -25);
    CHECK_EQ_I(jim_drumsampler_part_of(state, 0).level, 50);
    send(JIM_EVENT_NOTE_ON, NOTE(0), 127, 0, 0);
    run(1000);
    CHECK(out_l[500] > full / 2 - full / 50 && out_l[500] < full / 2 + full / 50);
    /* a new recording keeps each key's pitch, direction, mode and level */
    steps_input();
    record(12000);
    CHECK_EQ_I(jim_drumsampler_part_of(state, 0).level, 50);
    CHECK_EQ_I(jim_drumsampler_part_of(state, 5).pitch, 12);
    CHECK_EQ_I(jim_drumsampler_part_of(state, 5).end, 3000);
}

/* Six clicks a beat apart, from 3000 every 7000 frames, 600 frames each halving every 100; click k at -6 dB x k * fall
 * (fall 0: all alike). */
static void clicks_input(unsigned fall)
{
    for (uint32_t n = 0; n < LONG; n++) {
        const uint32_t after = n >= 3000u ? (n - 3000u) % 7000u : 7000u, k = n >= 3000u ? (n - 3000u) / 7000u : 0u;
        in[n] = after < 600u ? (q31)(0x30000000 >> (after / 100u + k * fall)) : 0;
    }
}

static void idles(void)
{
    for (int i = 0; i < 8; i++) {
        jim_engine_drumsampler.idle(state);
    }
}

/* Cut at hits at the default sensitivity (the rule before E162): six clicks become six parts, and the keys after them
 * take the hits again. */
static void test_cut_at_hits(void)
{
    fresh();
    clicks_input(0);
    record(45000);
    CHECK_EQ_I(jim_drumsampler_sensitivity(state), 5);
    send(JIM_EVENT_TAP, 0, 0, 7, 0); /* shift + orange click: the cut page */
    CHECK_EQ_I(jim_drumsampler_page(state), JIM_DRUMSAMPLER_PAGE_CUT);
    idles();
    CHECK_EQ_I(jim_drumsampler_hits(state), 6);
    CHECK_EQ_I(jim_drumsampler_part_of(state, 1).start, 45000 / 24); /* nothing applied yet */
    send(JIM_EVENT_TAP, 0, 0, 3, 0); /* orange click: apply */
    CHECK_EQ_I(jim_drumsampler_page(state), JIM_DRUMSAMPLER_PAGE_KIT);
    idles();
    for (unsigned k = 0; k < 24; k++) {
        const jim_drumsampler_part p = jim_drumsampler_part_of(state, k);
        const int32_t hit = 3000 + 7000 * (int32_t)(k % 6u);
        CHECK(p.start <= hit && p.start >= hit - 512);
        CHECK_EQ_I(p.end, k % 6u == 5u ? 45000 : jim_drumsampler_part_of(state, k + 1u).start);
    }
}

/* The sensitivity: clicks 6 dB apart, one more found every two steps (the floor 6 dB lower); a key on the cut page
 * plays the slice it would get; cancelling leaves the kit as it was; the sensitivity is kept, and saved. */
static void test_cut_sensitivity(void)
{
    fresh();
    clicks_input(1);
    record(45000);
    send(JIM_EVENT_TAP, 0, 0, 7, 0);
    static const struct { int8_t turn; uint8_t sensitivity, hits; } steps[] = {
        { 0, 5, 4 }, { -4, 1, 2 }, { 2, 3, 3 }, { 4, 7, 5 }, { 20, 9, 6 }, { -1, 8, 5 }, { -30, 1, 2 },
    };
    for (unsigned i = 0; i < sizeof steps / sizeof steps[0]; i++) {
        send(JIM_EVENT_TURN, 0, 0, JIM_DRUMSAMPLER_SENSITIVITY, steps[i].turn);
        CHECK_EQ_I(jim_drumsampler_sensitivity(state), steps[i].sensitivity);
        idles();
        CHECK_EQ_I(jim_drumsampler_hits(state), steps[i].hits);
    }
    send(JIM_EVENT_TURN, 0, 0, JIM_DRUMSAMPLER_IN, 5); /* other encoders do nothing here */
    send(JIM_EVENT_TURN, 0, 0, JIM_DRUMSAMPLER_PITCH, 5);
    CHECK_EQ_I(jim_drumsampler_part_of(state, 0).start, 0);
    CHECK_EQ_I(jim_drumsampler_part_of(state, 0).pitch, 0);
    /* sensitivity 1: two slices; key 3 (the second slice again: 3 % 2) plays the second click */
    send(JIM_EVENT_NOTE_ON, NOTE(3), 127, 0, 0);
    CHECK_EQ_I(jim_drumsampler_part_of(state, 3).end, 45000);
    CHECK(jim_drumsampler_part_of(state, 3).start <= 10000 && jim_drumsampler_part_of(state, 3).start >= 10000 - 512);
    run(1000);
    CHECK(peak(0, 300) > 0);
    send(JIM_EVENT_TAP, 0, 0, 0, 0); /* blue click: cancel */
    CHECK_EQ_I(jim_drumsampler_page(state), JIM_DRUMSAMPLER_PAGE_KIT);
    idles();
    for (unsigned k = 0; k < 24; k++) {
        CHECK_EQ_I(jim_drumsampler_part_of(state, k).start, (int32_t)(45000 / 24 * k));
    }
    send(JIM_EVENT_TAP, 0, 0, 7, 0); /* shift + orange click and the mic key leave too */
    send(JIM_EVENT_TAP, 0, 0, 7, 0);
    CHECK_EQ_I(jim_drumsampler_page(state), JIM_DRUMSAMPLER_PAGE_KIT);
    send(JIM_EVENT_TAP, 0, 0, 7, 0);
    send(JIM_EVENT_KEY, 0, 1, JIM_MKEY_MIC, 0);
    CHECK_EQ_I(jim_drumsampler_page(state), JIM_DRUMSAMPLER_PAGE_KIT);
    idles();
    CHECK_EQ_I(jim_drumsampler_part_of(state, 1).start, 45000 / 24);
    /* the sensitivity kept: 7 finds five; applied, the keys cycle through five */
    send(JIM_EVENT_TAP, 0, 0, 7, 0);
    send(JIM_EVENT_TURN, 0, 0, JIM_DRUMSAMPLER_SENSITIVITY, 6);
    CHECK_EQ_I(jim_drumsampler_sensitivity(state), 7);
    send(JIM_EVENT_TAP, 0, 0, 3, 0); /* applied before idle() worked them out: idle() does both */
    idles();
    for (unsigned k = 0; k < 24; k++) {
        const int32_t hit = 3000 + 7000 * (int32_t)(k % 5u);
        CHECK(jim_drumsampler_part_of(state, k).start <= hit && jim_drumsampler_part_of(state, k).start >= hit - 512);
    }
    CHECK_EQ_I(jim_drumsampler_part_of(state, 4).end, 45000);
    /* saved with the sound (version 2); a version 1 save loads at the default */
    uint8_t blob[512];
    const uint32_t bytes = jim_engine_drumsampler.save(state, blob, sizeof blob);
    CHECK_EQ_I(jim_engine_drumsampler.state_version, 2);
    fresh();
    CHECK_EQ_I(jim_engine_drumsampler.load(state, blob, bytes, 2), 0);
    CHECK_EQ_I(jim_drumsampler_sensitivity(state), 7);
    CHECK_EQ_I(jim_engine_drumsampler.load(state, blob, bytes, 1), 0);
    CHECK_EQ_I(jim_drumsampler_sensitivity(state), 5);
    CHECK_EQ_I(jim_drumsampler_part_of(state, 4).end, 45000);
}

/* The view eases on: idle() after each 33 ms of audio. */
static void settle(unsigned frames_33ms)
{
    for (unsigned i = 0; i < frames_33ms; i++) {
        run(1470);
        jim_engine_drumsampler.idle(state);
    }
}

/* The zoom (E162): a coarse turn of in shows the part filling 70% of the width; a fine one 10 ms around the in point;
 * 1.5 s without such a turn, or another control, and the whole again. */
static void test_zoom(void)
{
    fresh();
    steps_input();
    record(24000);
    int32_t a, b;
    settle(2);
    jim_drumsampler_view(state, &a, &b);
    CHECK_EQ_I(a, 0);
    CHECK_EQ_I(b, 24000);
    send(JIM_EVENT_NOTE_ON, NOTE(1), 1, 0, 0);
    send(JIM_EVENT_TURN, 0, 0, JIM_DRUMSAMPLER_IN, 1); /* the part: 1093-2000 */
    settle(20);
    jim_drumsampler_view(state, &a, &b);
    CHECK(b - a >= 907 * 10 / 7 - 2 && b - a <= 907 * 10 / 7 + 2);
    CHECK(a < 1093 && b > 2000 && (1093 - a) - (b - 2000) <= 2 && (1093 - a) - (b - 2000) >= -2);
    CHECK(jim_engine_drumsampler.animating(state));
    send(JIM_EVENT_TURN, 0, 0, JIM_DRUMSAMPLER_IN_FINE, 1); /* fine: 441 frames around 1095 */
    settle(25);
    jim_drumsampler_view(state, &a, &b);
    CHECK_EQ_I(b - a, 441);
    CHECK_EQ_I(a, 1095 - 220);
    send(JIM_EVENT_TURN, 0, 0, JIM_DRUMSAMPLER_OUT_FINE, -1); /* out, fine: around 1998 */
    settle(25);
    jim_drumsampler_view(state, &a, &b);
    CHECK_EQ_I(a, 1998 - 220);
    settle(45); /* 1.5 s after the last turn: easing back */
    settle(25);
    jim_drumsampler_view(state, &a, &b);
    CHECK_EQ_I(a, 0);
    CHECK_EQ_I(b, 24000);
    CHECK(!jim_engine_drumsampler.animating(state));
    /* another control: the whole at once (eased) */
    send(JIM_EVENT_TURN, 0, 0, JIM_DRUMSAMPLER_OUT, 1);
    settle(20);
    jim_drumsampler_view(state, &a, &b);
    CHECK(b - a < 24000);
    send(JIM_EVENT_TURN, 0, 0, JIM_DRUMSAMPLER_PITCH, 1);
    settle(20);
    jim_drumsampler_view(state, &a, &b);
    CHECK_EQ_I(b - a, 24000);
    /* another key ends it; the same key again keeps it */
    send(JIM_EVENT_TURN, 0, 0, JIM_DRUMSAMPLER_IN, 1);
    send(JIM_EVENT_NOTE_ON, NOTE(1), 1, 0, 0);
    settle(20);
    jim_drumsampler_view(state, &a, &b);
    CHECK(b - a < 24000);
    send(JIM_EVENT_NOTE_ON, NOTE(2), 1, 0, 0);
    settle(20);
    jim_drumsampler_view(state, &a, &b);
    CHECK_EQ_I(b - a, 24000);
}

/* Save and load, with the host filling bulk first; no bulk: nothing recorded, nothing played. */
static void test_save_load_and_no_memory(void)
{
    fresh();
    steps_input();
    record(24000);
    send(JIM_EVENT_NOTE_ON, NOTE(7), 1, 0, 0);
    send(JIM_EVENT_TURN, 0, 0, JIM_DRUMSAMPLER_PITCH, -4);
    uint8_t blob[512];
    const uint32_t bytes = jim_engine_drumsampler.save(state, blob, sizeof blob);
    CHECK(bytes > 0u && bytes <= 512u);
    CHECK_EQ_I(jim_engine_drumsampler.bulk_used(state), 48000);
    fresh();
    CHECK_EQ_I(jim_engine_drumsampler.load(state, blob, bytes, 1), 0);
    CHECK_EQ_I(jim_drumsampler_length(state), 24000);
    CHECK_EQ_I(jim_drumsampler_part_of(state, 7).pitch, -4);
    CHECK_EQ_I(jim_drumsampler_part_of(state, 23).start, 23000);
    CHECK_EQ_I(jim_engine_drumsampler.load(state, blob, bytes, 9), -1);
    CHECK_EQ_I(jim_engine_drumsampler.load(state, 0, 4800, 0), 0); /* a bare sample (the library's): cut in 24 */
    CHECK_EQ_I(jim_drumsampler_length(state), 2400);
    CHECK_EQ_I(jim_drumsampler_part_of(state, 1).start, 100);
    CHECK_EQ_I(jim_drumsampler_part_of(state, 7).pitch, -4); /* the keys keep their settings */
    fresh_with(0);
    record(4000);
    CHECK_EQ_I(jim_drumsampler_length(state), 0);
    send(JIM_EVENT_KEY, 0, 1, JIM_MKEY_MIC, 0);
    send(JIM_EVENT_NOTE_ON, NOTE(0), 127, 0, 0);
    run(1000);
    CHECK_EQ_I(peak(0, 1000), 0);
}

/* ---- the screen ---- */

static jim_rgb565 pixels[320 * 160];

static const char *drawn(const char *name)
{
    const jim_canvas c = { pixels, 320, 160, 320, 0, 0, 0 };
    jim_engine_drumsampler.idle(state);
    jim_ui_begin();
    jim_engine_drumsampler.visual(state, &c, 6, 6, 314, 70); /* the page area's top half */
    const jim_ui_item *item = jim_ui_find(name);
    return item ? item->value : "";
}

static int text_is(const char *got, const char *want)
{
    if (!jim_str_equal(got, want)) {
        test_print("     got ");
        test_print(got);
        test_print(", wanted ");
        test_print(want);
        test_print("\n");
        return 0;
    }
    return 1;
}

static void test_screen(void)
{
    fresh();
    CHECK(text_is(drawn("empty"), "no sample"));
    send(JIM_EVENT_TAP, 0, 0, 3, 0);
    CHECK(text_is(drawn("drumsampler.page"), "sampling"));
    CHECK(text_is(drawn("drumsampler.time"), "0.00 s / 24.00 s"));
    CHECK(jim_engine_drumsampler.controls(state)->taps[0] != 0);
    send(JIM_EVENT_TAP, 0, 0, 0, 0); /* blue click: back */
    CHECK(text_is(drawn("drumsampler.page"), "kit"));
    steps_input();
    record(24000);
    send(JIM_EVENT_NOTE_ON, NOTE(2), 100, 0, 0);
    CHECK(text_is(drawn("drumsampler.key"), "3"));
    CHECK(text_is(drawn("drumsampler.in"), "0.04 s"));
    CHECK(text_is(drawn("drumsampler.out"), "0.06 s"));
    CHECK(text_is(drawn("drumsampler.pitch"), "0 st"));
    CHECK(text_is(drawn("drumsampler.mode"), "to end"));
    CHECK(text_is(drawn("drumsampler.level"), "100%"));
    CHECK(text_is(drawn("drumsampler.direction"), "-> fwd"));
    CHECK(text_is(drawn("drumsampler.zoom"), "off"));
    CHECK(text_is(drawn("drumsampler.view"), "whole"));
    send(JIM_EVENT_TURN, 0, 0, JIM_DRUMSAMPLER_OUT_FINE, 1);
    CHECK(text_is(drawn("drumsampler.zoom"), "fine"));
    /* the cut page */
    send(JIM_EVENT_TAP, 0, 0, 7, 0);
    CHECK(text_is(drawn("drumsampler.page"), "cut"));
    CHECK(text_is(drawn("drumsampler.sensitivity"), "5"));
    CHECK(text_is(drawn("drumsampler.rise"), "+6 db"));
    CHECK(text_is(drawn("drumsampler.floor"), "-18 db"));
    CHECK(text_is(drawn("drumsampler.hits"), "none")); /* steps, no sudden rise: nothing to cut */
    CHECK(jim_str_equal(jim_engine_drumsampler.controls(state)->taps[3], "apply"));
    send(JIM_EVENT_TURN, 0, 0, JIM_DRUMSAMPLER_SENSITIVITY, -4);
    CHECK(text_is(drawn("drumsampler.rise"), "+12 db"));
    CHECK(text_is(drawn("drumsampler.floor"), "-6 db"));
}

/* ---- golden ---- */

static const jim_event session[] = {
    { .frame = 0, .type = JIM_EVENT_TAP, .param = 3 },
    { .frame = 10, .type = JIM_EVENT_NOTE_ON, .note = NOTE(4), .velocity = 90 },
    { .frame = 12001, .type = JIM_EVENT_NOTE_OFF, .note = NOTE(4) },
    { .frame = 12500, .type = JIM_EVENT_NOTE_ON, .note = NOTE(0), .velocity = 127 },
    { .frame = 12900, .type = JIM_EVENT_NOTE_ON, .note = NOTE(9), .velocity = 64 },
    { .frame = 13200, .type = JIM_EVENT_TURN, .param = JIM_DRUMSAMPLER_PITCH, .value = 7 },
    { .frame = 13200, .type = JIM_EVENT_TURN, .param = JIM_DRUMSAMPLER_MODE, .value = 2 },
    { .frame = 13201, .type = JIM_EVENT_NOTE_ON, .note = NOTE(9), .velocity = 127 },
    { .frame = 14000, .type = JIM_EVENT_NOTE_ON, .note = NOTE(23), .velocity = 100 },
    { .frame = 14000, .type = JIM_EVENT_TURN, .param = JIM_DRUMSAMPLER_DIRECTION, .value = 1 },
    { .frame = 14000, .type = JIM_EVENT_TURN, .param = JIM_DRUMSAMPLER_LEVEL, .value = -10 },
    { .frame = 14333, .type = JIM_EVENT_NOTE_ON, .note = NOTE(23), .velocity = 100 },
    { .frame = 15555, .type = JIM_EVENT_NOTE_ON, .note = NOTE(12), .velocity = 80 },
    { .frame = 16000, .type = JIM_EVENT_NOTE_OFF, .note = NOTE(9) },
    { .frame = 16000, .type = JIM_EVENT_NOTE_ON, .note = NOTE(1), .velocity = 127 },
};
#define SESSION_EVENTS (sizeof session / sizeof session[0])
#define SESSION_FRAMES 22000u

static uint32_t session_hash(uint32_t block)
{
    fresh();
    const uint32_t a = (uint32_t)((97ull << 32) / 44100u);
    for (uint32_t n = 0; n < SESSION_FRAMES; n++) { /* a low sine, and a decaying burst every 500 frames */
        in[n] = (jim_sine_at(a * n) >> 2) + (n % 500u < 64u ? (q31)((0x1000000u * (64u - n % 500u)) ^ (n * 2654435761u >> 8))
                                                              : 0);
    }
    uint32_t hash = TEST_HASH_START, at = 0;
    unsigned next = 0;
    while (at < SESSION_FRAMES) {
        while (next < SESSION_EVENTS && session[next].frame <= at) {
            jim_engine_drumsampler.handle_event(state, &session[next++]);
        }
        uint32_t n = SESSION_FRAMES - at < block ? SESSION_FRAMES - at : block;
        if (next < SESSION_EVENTS && session[next].frame - at < n) {
            n = session[next].frame - at;
        }
        jim_engine_drumsampler.process(state, in + at, in + at, out_l, out_r, n);
        hash = test_hash_stereo(hash, out_l, out_r, n);
        at += n;
    }
    return hash;
}

static void test_golden_and_block_size_invariance(void)
{
    const uint32_t h64 = session_hash(64);
    test_print("     session hash ");
    test_print_hex(h64);
    test_print("\n");
    if (GOLDEN != 0u) {
        CHECK_EQ_I(h64, GOLDEN);
    }
    CHECK_EQ_I(session_hash(1), h64);
    CHECK_EQ_I(session_hash(7), h64);
    CHECK_EQ_I(session_hash(32), h64);
    CHECK_EQ_I(session_hash(128), h64);
}

int main(void)
{
    RUN(test_descriptor);
    RUN(test_cut_in_24);
    RUN(test_modes);
    RUN(test_controls);
    RUN(test_cut_at_hits);
    RUN(test_cut_sensitivity);
    RUN(test_zoom);
    RUN(test_save_load_and_no_memory);
    RUN(test_screen);
    RUN(test_golden_and_block_size_invariance);
    return test_summary();
}
