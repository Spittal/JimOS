/*
 * The mixer (docs/plans/m5-mix.md, ADR 0009) through its module ABI: at its defaults the tape's own sum, bit for bit
 * (with the real tape); every level and pan against a 64-bit reference; constant power; ramps that don't depend on
 * the block size; banks for any track count; saturation; in place; save and load; a golden hash.
 */
#include "jim/engines/mixer.h"
#include "jim/engines/tape.h"
#include "jim/ui.h"
#include "support/test.h"

#include "../gains.h"

#define BLOCK 64u
#define MAX_TRACKS JIM_TRACKS_MAX /* as many as the tracks service lends (E285) */

static uint64_t state[512];
static q31 track_data[MAX_TRACKS][BLOCK];
static q31 *tracks[MAX_TRACKS];
static jim_tracks_status lent; /* the tracks service's state (E285) */
static const jim_tracks_service lent_service = { .state = &lent };
static q31 live_l[BLOCK], live_r[BLOCK], out_l[BLOCK], out_r[BLOCK];
static jim_sends_status sends; /* the sends service's state (E357) */
static const jim_sends_service sends_service = { .state = &sends };
static q31 bus[JIM_SENDS][2][BLOCK];
static uint32_t seed;
static jim_rgb565 pixels[320 * 160];

static uint32_t rnd(void)
{
    seed = seed * 1664525u + 1013904223u;
    return seed;
}

/* A track sample as a multitrack gives one: a 16-bit sample times a Q12 gain, shifted up by 4 (the tape's form). */
static q31 sample(void)
{
    const int32_t v = (int32_t)(int16_t)(rnd() >> 16) >> 2; /* quarter scale: eight of them don't saturate often */
    const int32_t gain = (int32_t)(rnd() >> 20); /* 0..4095 */
    return (q31)((uint32_t)(v * gain) << 4);
}

static void start(uint8_t count)
{
    CHECK(jim_engine_mixer.state_size <= sizeof state);
    for (unsigned i = 0; i < sizeof state / sizeof state[0]; i++) {
        state[i] = 0;
    }
    jim_module_config config = { .max_frames = BLOCK };
    config.tracks = &lent_service; /* the tracks service (E285): the multitrack's count, the buffers lent a call */
    config.sends = &sends_service; /* E357: lent only where a test lends them */
    sends.lent = 0;
    lent.count = count;
    lent.lent = 0;
    lent.stereo = 0;
    jim_engine_mixer.init(state, &config);
    for (unsigned t = 0; t < MAX_TRACKS; t++) {
        tracks[t] = track_data[t];
    }
    seed = 12345u;
}

/* E350: the encoders: blue and green the sends, white the pan, orange the level */
#define SEND1 0u
#define SEND2 1u
#define PAN 2u
#define LEVEL 3u

static void turn(uint8_t param, int detents)
{
    const jim_event e = { 0, JIM_EVENT_TURN, 0, 0, param, (q15)detents };
    jim_engine_mixer.handle_event(state, &e);
}

static void key_shift(jim_module_key k, int shift)
{
    const jim_event down = { 0, JIM_EVENT_KEY, (uint8_t)shift, 1, (uint8_t)k, 0 };
    const jim_event up = { 0, JIM_EVENT_KEY, (uint8_t)shift, 0, (uint8_t)k, 0 };
    jim_engine_mixer.handle_event(state, &down);
    jim_engine_mixer.handle_event(state, &up);
}

static void key(jim_module_key k)
{
    key_shift(k, 0);
}

/* Track t (0..7) chosen with its number key (the owner, 2026-12-04). */
static void choose(unsigned t)
{
    key((jim_module_key)(JIM_MKEY_S1 + t));
}

static void fill(uint32_t count, uint32_t frames, int with_live)
{
    for (uint32_t i = 0; i < frames; i++) {
        for (uint32_t t = 0; t < count; t++) {
            track_data[t][i] = sample();
        }
        live_l[i] = with_live ? (q31)rnd() >> 2 : 0;
        live_r[i] = with_live ? (q31)rnd() >> 2 : 0;
    }
}

/* The mixer's process() with `count` tracks lent, as the core lends them for a chunk. */
static void mix_into(uint32_t count, const q31 *il, const q31 *ir, q31 *ol, q31 *or_, uint32_t frames)
{
    for (uint32_t t = 0; t < JIM_TRACKS_MAX; t++) {
        lent.track[t] = t < MAX_TRACKS ? tracks[t] : 0;
    }
    lent.lent = (uint8_t)count;
    jim_engine_mixer.process(state, il, ir, ol, or_, frames);
    lent.lent = 0;
}

static void mix(uint32_t count, uint32_t frames)
{
    mix_into(count, live_l, live_r, out_l, out_r, frames);
}

static int32_t sat16(int64_t v)
{
    return v > 32767 ? 32767 : v < -32768 ? -32768 : (int32_t)v;
}

static q31 add_sat(q31 a, int64_t b)
{
    const int64_t v = (int64_t)a + b;
    return v > Q31_MAX ? Q31_MAX : v < Q31_MIN ? Q31_MIN : (q31)v;
}

/* The defaults: out = live + the tracks' sum, 16-bit as the tape makes it, for any count. */
static void test_defaults_are_the_sum(void)
{
    static const uint8_t counts[] = { 1, 2, 3, 8, 12, 16 };
    for (unsigned k = 0; k < sizeof counts; k++) {
        start(counts[k]);
        for (unsigned block = 0; block < 20; block++) {
            fill(counts[k], BLOCK, block & 1u);
            mix(counts[k], BLOCK);
            for (uint32_t i = 0; i < BLOCK; i++) {
                int64_t sum = 0;
                for (uint32_t t = 0; t < counts[k]; t++) {
                    sum += track_data[t][i] >> 4;
                }
                const q31 want = add_sat(live_l[i], (int64_t)sat16(sum >> 12) << 16);
                CHECK_EQ_I(out_l[i], want);
                CHECK_EQ_I(out_r[i], add_sat(live_r[i], (int64_t)sat16(sum >> 12) << 16));
                if (out_l[i] != want) {
                    return;
                }
            }
        }
    }
}

/* With the real tape: its process() with silence in equals its tracks through the mixer at its defaults. */
static uint64_t tape_a[JIM_TAPE_STATE_BYTES / 8u], tape_b[JIM_TAPE_STATE_BYTES / 8u];
static int16_t pool_a[4 * 44100], pool_b[4 * 44100]; /* E303: the tape needs two chunks' room at least */

static void tape_event(void *s, jim_event_type type, uint8_t param, int down, q15 value)
{
    const jim_event e = { 0, type, 0, (uint8_t)down, param, value };
    jim_engine_tape.handle_event(s, &e);
}

static void test_with_the_tape(void)
{
    start(JIM_TAPE_TRACKS);
    const jim_module_config ca = { .max_frames = BLOCK, .bulk = pool_a, .bulk_bytes = sizeof pool_a };
    static jim_tracks_status tape_lent; /* the second tape's: its tracks lent, into the mixer's buffers */
    static const jim_tracks_service tape_service = { .state = &tape_lent };
    tape_lent.count = tape_lent.lent = JIM_TAPE_TRACKS;
    for (unsigned t = 0; t < JIM_TAPE_TRACKS; t++) {
        tape_lent.track[t] = tracks[t];
    }
    const jim_module_config cb = { .max_frames = BLOCK, .bulk = pool_b, .bulk_bytes = sizeof pool_b,
                                   .tracks = &tape_service };
    jim_engine_tape.init(tape_a, &ca);
    jim_engine_tape.init(tape_b, &cb);
    void *both[2] = { tape_a, tape_b };
    q31 in[BLOCK], ta_l[BLOCK], ta_r[BLOCK], tb_l[BLOCK], tb_r[BLOCK];
    int bad = 0;
    /* record three tracks of noise on both, then play: one through process, the other through the mixer */
    for (unsigned phase = 0; phase < 4; phase++) {
        for (unsigned k = 0; k < 2; k++) {
            if (phase < 3) {
                tape_event(both[k], JIM_EVENT_KEY, (uint8_t)(JIM_MKEY_T1 + phase), 1, 0);
                tape_event(both[k], JIM_EVENT_KEY, (uint8_t)(JIM_MKEY_T1 + phase), 0, 0);
                tape_event(both[k], JIM_EVENT_KEY, JIM_MKEY_REC, 1, 0);
            }
            tape_event(both[k], JIM_EVENT_KEY, JIM_MKEY_PLAY, 1, 0);
            tape_event(both[k], JIM_EVENT_KEY, JIM_MKEY_PLAY, 0, 0);
            if (phase < 3) {
                tape_event(both[k], JIM_EVENT_KEY, JIM_MKEY_REC, 0, 0);
            }
        }
        const uint32_t seed_at = seed;
        for (unsigned block = 0; block < 60; block++) {
            for (uint32_t i = 0; i < BLOCK; i++) {
                in[i] = phase < 3 ? (q31)(rnd() & 0xFFFF0000u) >> 1 : 0;
            }
            jim_engine_tape.process(tape_a, in, in, ta_l, ta_r, BLOCK);
            jim_engine_tape.process(tape_b, in, in, tb_l, tb_r, BLOCK);
            if (phase == 3) {
                for (uint32_t i = 0; i < BLOCK; i++) {
                    live_l[i] = live_r[i] = 0;
                }
                mix(JIM_TAPE_TRACKS, BLOCK);
                for (uint32_t i = 0; i < BLOCK; i++) {
                    bad += out_l[i] != ta_l[i] || out_r[i] != ta_r[i];
                }
            }
        }
        (void)seed_at;
        for (unsigned k = 0; k < 2; k++) { /* stop, back to the start */
            tape_event(both[k], JIM_EVENT_KEY, JIM_MKEY_STOP, 1, 0);
            tape_event(both[k], JIM_EVENT_KEY, JIM_MKEY_STOP, 0, 0);
            if (phase < 3) {
                tape_event(both[k], JIM_EVENT_KEY, JIM_MKEY_STOP, 1, 0);
                tape_event(both[k], JIM_EVENT_KEY, JIM_MKEY_LEFT, 1, 0);
                tape_event(both[k], JIM_EVENT_KEY, JIM_MKEY_LEFT, 0, 0);
                tape_event(both[k], JIM_EVENT_KEY, JIM_MKEY_STOP, 0, 0);
            }
        }
    }
    CHECK_EQ_I(bad, 0);
    CHECK(ta_l[BLOCK - 1u] != 0 || ta_l[0] != 0);
}

/* Settles the gains (runs past the ramp) with silence. */
static void settle(uint32_t count)
{
    for (uint32_t i = 0; i < BLOCK; i++) {
        for (uint32_t t = 0; t < count; t++) {
            track_data[t][i] = 0;
        }
        live_l[i] = live_r[i] = 0;
    }
    for (unsigned b = 0; b < 20; b++) {
        mix(count, BLOCK);
    }
}

/* The table values the reference uses: exported by the mixer's gains (gains.h is private; its arrays are not). */
extern const q31 mixer_level_gain[100];
extern const int16_t mixer_pan_gain[101][2]; /* Q14 */

/* One track at every level and every pan, against the 64-bit product of the track and the exact table gain: within
 * two 16-bit steps (the sample is taken at 16 bits and the gain at Q14). */
static void test_levels_and_pans_against_reference(void)
{
    static const q31 edges[] = { (q31)(32767u << 16), (q31)0x80000000u, 1 << 16, -(1 << 16), (q31)(12345u << 16),
                                 -(q31)(23456u << 16), 0 };
    int bad = 0;
    for (int level = 0; level <= 99; level += 3) {
        for (int pan = -50; pan <= 50; pan += 5) {
            start(1);
            turn(LEVEL, level - 99);
            turn(PAN, pan);
            settle(1);
            for (unsigned k = 0; k < sizeof edges / sizeof edges[0]; k++) {
                track_data[0][0] = edges[k];
                live_l[0] = live_r[0] = 0;
                mix(1, 1);
                for (unsigned side = 0; side < 2; side++) {
                    const int64_t g = level == 99 ? (int64_t)mixer_pan_gain[pan + 50][side] << 31
                                                  : (int64_t)mixer_level_gain[level] * mixer_pan_gain[pan + 50][side];
                    /* x / 2^16 * g / 2^45 (x * g / 2^61), pre-shifted to stay in 64 bits */
                    const int64_t want = sat16((((int64_t)edges[k] >> 8) * (g >> 23)) >> 30);
                    const int64_t got = (side ? out_r[0] : out_l[0]) >> 16;
                    const int64_t d = got - want;
                    if ((d < -2 || d > 2) && bad++ < 3) {
                        test_print("    level ");
                        test_print_int(level);
                        test_print(" pan ");
                        test_print_int(pan);
                        test_print(": ");
                        test_print_int(got);
                        test_print(" (wanted ");
                        test_print_int(want);
                        test_print(")\n");
                    }
                }
            }
        }
    }
    CHECK_EQ_I(bad, 0);
}

/* Constant power, normalised to the centre: left^2 + right^2 is twice the centre's (unity) everywhere. */
static void test_constant_power(void)
{
    for (int p = 0; p <= 100; p++) {
        const int32_t l = mixer_pan_gain[p][0], r = mixer_pan_gain[p][1];
        const int32_t d = l * l + r * r - 2 * 16384 * 16384; /* Q28; rounding the gains to Q14 leaves at most ~2^15 */
        CHECK(d > -40000 && d < 40000);
    }
    CHECK_EQ_I(mixer_pan_gain[50][0], 16384);
    CHECK_EQ_I(mixer_pan_gain[50][1], 16384);
    CHECK_EQ_I(mixer_pan_gain[0][1], 0);
    CHECK_EQ_I(mixer_pan_gain[100][0], 0);
}

/* Hard left is +3 dB on the left, nothing on the right; full tracks saturate as the tape does. */
static void test_pan_and_saturation(void)
{
    start(1);
    turn(PAN, -50);
    settle(1);
    track_data[0][0] = (q31)(16384u << 16);
    live_l[0] = live_r[0] = 0;
    mix(1, 1);
    CHECK_EQ_I(out_r[0], 0);
    const int32_t left = out_l[0] >> 16; /* 16384 * sqrt(2) = 23170 */
    CHECK(left >= 23169 && left <= 23171);
    start(8);
    for (uint32_t t = 0; t < 8; t++) {
        track_data[t][0] = (q31)(30000u << 16);
    }
    live_l[0] = Q31_MAX;
    live_r[0] = Q31_MIN;
    mix(8, 1);
    CHECK_EQ_I(out_l[0], Q31_MAX);
    CHECK_EQ_I(out_r[0], Q31_MIN + (q31)(32767u << 16)); /* the tracks' 16-bit top, plus full-scale negative live */
}

/* A level change ramps (no jump), and the same events give the same bits whatever the block size. */
static uint32_t render(uint32_t block)
{
    start(4);
    uint32_t hash = TEST_HASH_START;
    for (uint32_t done = 0; done < 4096u;) {
        if (done == 1024u) { /* track 1's level, track 2's pan */
            choose(0);
            turn(LEVEL, -60);
            choose(1);
            turn(PAN, 30);
        }
        if (done == 2048u) { /* track 1's level, track 4's pan and level */
            choose(0);
            turn(LEVEL, 40);
            choose(3);
            turn(PAN, -50);
            turn(LEVEL, -99);
        }
        const uint32_t n = 4096u - done < block ? 4096u - done : block;
        const uint32_t to_event = done < 1024u ? 1024u - done : done < 2048u ? 2048u - done : n;
        const uint32_t m = n < to_event ? n : to_event;
        fill(4, m, 1);
        mix(4, m);
        hash = test_hash_stereo(hash, out_l, out_r, m);
        done += m;
    }
    return hash;
}

static void test_block_size_invariance_and_golden(void)
{
    const uint32_t h64 = render(64), h7 = render(7), h1 = render(1);
    CHECK_EQ_I(h7, h64);
    CHECK_EQ_I(h1, h64);
    test_print("    hash ");
    test_print_hex(h64);
    test_print("\n");
    CHECK_EQ_I(h64, 0x18961c15u); /* the golden: four tracks through two level and pan changes (checked by hand: m5-mix.md) */
}

static void test_ramp(void)
{
    start(1);
    for (uint32_t i = 0; i < BLOCK; i++) {
        track_data[0][i] = (q31)(20000u << 16);
        live_l[i] = live_r[i] = 0;
    }
    mix(1, BLOCK);
    CHECK_EQ_I(out_l[BLOCK - 1u] >> 16, 20000);
    turn(LEVEL, -99); /* to silence: over about 512 frames, not at once */
    mix(1, BLOCK);
    CHECK(out_l[0] >> 16 > 19000);
    CHECK(out_l[BLOCK - 1u] >> 16 < out_l[0] >> 16);
    for (unsigned b = 0; b < 8; b++) {
        mix(1, BLOCK);
    }
    CHECK_EQ_I(out_l[BLOCK - 1u], 0);
}

/* One track at a time (the owner, 2026-12-04): the number keys choose it, the arrows step; the T keys are the mixer
 * key's pages, not tracks; orange its level, white its pan, blue and green its sends (E350); a track past the
 * multitrack's can't be chosen. */
static void test_choosing(void)
{
    start(8);
    turn(LEVEL, -9); /* track 1 */
    choose(4);
    turn(LEVEL, -19); /* track 5 */
    turn(PAN, 10);  /* track 5's pan */
    turn(SEND1, 30); /* blue: track 5's send 1 */
    turn(SEND2, 99); /* green: its send 2, to the top */
    key(JIM_MKEY_S2); /* the number key 2 */
    turn(LEVEL, -1);
    key(JIM_MKEY_RIGHT); /* on to 3 */
    key(JIM_MKEY_LEFT);
    key(JIM_MKEY_LEFT); /* back to 1 */
    key(JIM_MKEY_LEFT); /* no further */
    const jim_canvas c = { pixels, 320, 160, 320, 0, 0, 0 };
    jim_ui_set_safe((jim_rect){ 0, 0, 317, 147 });
    jim_ui_begin();
    jim_engine_mixer.draw(state, &c);
    const jim_ui_item *it;
    CHECK((it = jim_ui_find("mixer.level.1")) && jim_str_equal(it->value, "90"));
    CHECK((it = jim_ui_find("mixer.level.2")) && jim_str_equal(it->value, "98"));
    CHECK((it = jim_ui_find("mixer.level.5")) && jim_str_equal(it->value, "80"));
    CHECK((it = jim_ui_find("mixer.pan.5")) && jim_str_equal(it->value, "r10"));
    CHECK((it = jim_ui_find("mixer.pan.1")) && jim_str_equal(it->value, "c"));
    CHECK((it = jim_ui_find("mixer.selected")) && jim_str_equal(it->value, "1"));
    CHECK((it = jim_ui_find("mixer.level_shown")) && jim_str_equal(it->value, "yes"));
    CHECK(jim_ui_find("mixer.level.9") == 0);
    CHECK(jim_str_equal(jim_engine_mixer.controls(state)->params[LEVEL].name, "level 1"));
    choose(4);
    CHECK(jim_str_equal(jim_engine_mixer.controls(state)->params[PAN].name, "pan 5"));

    key(JIM_MKEY_T2); /* not the mixer's: nothing */
    CHECK(jim_str_equal(jim_engine_mixer.controls(state)->params[PAN].name, "pan 5"));
    CHECK((jim_engine_mixer.keys & JIM_MKEY_BIT(JIM_MKEY_T1)) == 0);

    start(2); /* two tracks: 3 can't be chosen */
    key(JIM_MKEY_S3);
    jim_ui_begin();
    jim_engine_mixer.draw(state, &c);
    CHECK((it = jim_ui_find("mixer.selected")) && jim_str_equal(it->value, "1"));
    CHECK(jim_ui_find("mixer.level.3") == 0);

    start(0); /* no multitrack */
    jim_ui_begin();
    jim_engine_mixer.draw(state, &c);
    CHECK((it = jim_ui_find("mixer.selected")) && jim_str_equal(it->value, "none"));
}

/* E353: what the mixer shows for `name`, drawn now. */
static const char *shown(const char *name)
{
    static const jim_canvas c = { pixels, 320, 160, 320, 0, 0, 0 };
    jim_ui_set_safe((jim_rect){ 0, 0, 317, 147 });
    jim_ui_begin();
    jim_engine_mixer.draw(state, &c);
    const jim_ui_item *it = jim_ui_find(name);
    return it ? it->value : "";
}

/* One frame of tracks 1 and 2 (16-bit a and b, as the tape gives them at full motion), the rest silent, no live. */
static void mix_pair(int32_t a, int32_t b)
{
    for (uint32_t t = 0; t < 8u; t++) {
        track_data[t][0] = t == 0 ? (q31)((uint32_t)a << 16) : t == 1 ? (q31)((uint32_t)b << 16) : 0;
    }
    live_l[0] = live_r[0] = 0;
    mix(8, 1);
}

/* A stereo pair (the tracks service's `stereo`, the tape's word): its first track hard left and its second hard
 * right, each at unity; orange on either moves both levels; white is the pair's balance; unlinked, as they were. */
static void test_stereo_pairs(void)
{
    start(8);
    turn(PAN, -20); /* track 1's own pan, before the pair */
    lent.stereo = 1; /* tracks 1-2 linked: process() aims again */
    settle(8);
    mix_pair(1000, -3000);
    CHECK_EQ_I(out_l[0] >> 16, 1000);
    CHECK_EQ_I(out_r[0] >> 16, -1799); /* the balance left 20 of 50: the right x (1 - 20 / 50), linear */
    CHECK(jim_str_equal(shown("mixer.pan.1"), "l50"));
    CHECK(jim_str_equal(shown("mixer.pan.2"), "r50"));
    CHECK(jim_str_equal(shown("mixer.balance.2"), "l20")); /* track 1's pan, now the pair's balance */
    CHECK(jim_str_equal(shown("mixer.stereo"), "1"));
    CHECK(jim_str_equal(jim_engine_mixer.controls(state)->params[LEVEL].name, "level 1-2"));
    CHECK(jim_str_equal(jim_engine_mixer.controls(state)->params[PAN].name, "balance 1-2"));
    turn(PAN, 20); /* the balance to the centre */
    settle(8);
    mix_pair(1000, -3000);
    CHECK_EQ_I(out_l[0] >> 16, 1000);
    CHECK_EQ_I(out_r[0] >> 16, -3000);
    choose(1);  /* track 2 */
    turn(LEVEL, -9); /* both to 90 */
    CHECK(jim_str_equal(shown("mixer.level.1"), "90"));
    CHECK(jim_str_equal(shown("mixer.level.2"), "90"));
    CHECK(jim_str_equal(jim_engine_mixer.controls(state)->params[LEVEL].name, "level 1-2"));
    settle(8);
    mix_pair(8000, 8000);
    const int32_t at90 = out_l[0] >> 16;
    CHECK_EQ_I(out_r[0] >> 16, at90); /* the same gain both sides */
    CHECK(at90 < 8000 && at90 > 4000);
    choose(0);
    turn(LEVEL, 4); /* from track 1: both to 94 */
    CHECK(jim_str_equal(shown("mixer.level.2"), "94"));
    turn(LEVEL, 5);
    turn(PAN, 25); /* the balance right: the left side falls, the right stays */
    settle(8);
    mix_pair(8000, 8000);
    CHECK_EQ_I(out_r[0] >> 16, 8000);
    CHECK(out_l[0] >> 16 > 3980 && out_l[0] >> 16 < 4010); /* linear: half at the halfway */
    CHECK(jim_str_equal(shown("mixer.balance.1"), "r25"));
    turn(PAN, 50); /* to the end: the left side silent */
    settle(8);
    mix_pair(8000, 8000);
    CHECK_EQ_I(out_l[0] >> 16, 0);
    CHECK_EQ_I(out_r[0] >> 16, 8000);
    /* 3-4 not linked: still in the middle */
    track_data[2][0] = (q31)(500u << 16);
    lent.stereo = 1;
    live_l[0] = live_r[0] = 0;
    track_data[0][0] = track_data[1][0] = 0;
    mix(8, 1);
    CHECK_EQ_I(out_l[0] >> 16, 500);
    CHECK_EQ_I(out_r[0] >> 16, 500);
    /* unlinked: each track's own pan again (track 1's is what the balance left: r50) */
    lent.stereo = 0;
    settle(8);
    mix_pair(1000, 1000);
    CHECK_EQ_I(out_l[0] >> 16, 1000); /* track 2 centred, at unity; track 1 hard right */
    CHECK(out_r[0] >> 16 > 1000 + 1000);
    CHECK(jim_str_equal(shown("mixer.pan.2"), "c"));
    CHECK(jim_str_equal(jim_engine_mixer.controls(state)->params[PAN].name, "pan 1"));
    lent.stereo = 0;
}

/* In place: the live sound in the output buffers. */
static void test_in_place(void)
{
    start(2);
    fill(2, BLOCK, 1);
    mix_into(2, live_l, live_r, out_l, out_r, BLOCK);
    static q31 a[BLOCK], b[BLOCK];
    for (uint32_t i = 0; i < BLOCK; i++) {
        a[i] = out_l[i];
        b[i] = out_r[i];
    }
    start(2);
    mix_into(2, live_l, live_r, live_l, live_r, BLOCK);
    int bad = 0;
    for (uint32_t i = 0; i < BLOCK; i++) {
        bad += live_l[i] != a[i] || live_r[i] != b[i];
    }
    CHECK_EQ_I(bad, 0);
}

static void test_save_and_load(void)
{
    static uint8_t saved[128];
    start(8);
    turn(LEVEL, -30);
    choose(2);
    turn(PAN, -20);
    choose(5);
    const uint32_t n = jim_engine_mixer.save(state, saved, sizeof saved);
    CHECK(n > 0);
    start(8);
    CHECK_EQ_I(jim_engine_mixer.load(state, saved, n, JIM_MIXER_STATE_SAVE), 0);
    CHECK_EQ_I(jim_engine_mixer.load(state, saved, n, JIM_MIXER_STATE_SAVE + 1u), -1);
    const jim_canvas c = { pixels, 320, 160, 320, 0, 0, 0 };
    jim_ui_begin();
    jim_engine_mixer.draw(state, &c);
    const jim_ui_item *it;
    CHECK((it = jim_ui_find("mixer.level.1")) && jim_str_equal(it->value, "69"));
    CHECK((it = jim_ui_find("mixer.pan.3")) && jim_str_equal(it->value, "l20"));
    CHECK((it = jim_ui_find("mixer.selected")) && jim_str_equal(it->value, "6"));
}

/* E350: the sends are kept and saved; a version 1 save (no sends) still loads, its sends 0. */
static void test_sends_saved(void)
{
    static uint8_t saved[128];
    start(8);
    choose(2);
    turn(SEND1, 40);
    turn(SEND2, 120); /* clamped to 99 */
    const uint32_t n = jim_engine_mixer.save(state, saved, sizeof saved);
    CHECK_EQ_I(n, 65u);
    start(8);
    CHECK_EQ_I(jim_engine_mixer.load(state, saved, n, JIM_MIXER_STATE_SAVE), 0);
    const jim_canvas c = { pixels, 320, 160, 320, 0, 0, 0 };
    jim_ui_begin();
    jim_engine_mixer.draw(state, &c);
    const jim_ui_item *it;
    CHECK((it = jim_ui_find("mixer.send1.3")) && jim_str_equal(it->value, "40"));
    CHECK((it = jim_ui_find("mixer.send2.3")) && jim_str_equal(it->value, "99"));
    CHECK((it = jim_ui_find("mixer.send1.1")) && jim_str_equal(it->value, "0"));
    start(8);
    CHECK_EQ_I(jim_engine_mixer.load(state, saved, 33u, 1u), 0); /* version 1: levels, pans, the track */
    jim_ui_begin();
    jim_engine_mixer.draw(state, &c);
    CHECK((it = jim_ui_find("mixer.send1.3")) && jim_str_equal(it->value, "0"));
    CHECK_EQ_I(jim_engine_mixer.load(state, saved, 33u, JIM_MIXER_STATE_SAVE), -1); /* too short for version 2 */
}

/* E357: a track's send, post-fader and post-pan, into its bus as the core lends it, against a 64-bit reference once
 * its ramps have settled; send 2 has no effect (its bus null): nothing is spent on it; the mix itself unchanged. */
static void settle_sends(int lend)
{
    choose(1);
    turn(PAN, 20);  /* r20 */
    turn(LEVEL, -30); /* 69 */
    turn(SEND1, 70);
    for (unsigned b = 0; b < 40u; b++) { /* the gains (~12 ms) and the send (~23 ms) settle */
        fill(4, BLOCK, 1);
        sends.bus[0][0] = bus[0][0];
        sends.bus[0][1] = bus[0][1];
        sends.bus[1][0] = sends.bus[1][1] = 0;
        sends.lent = (uint8_t)lend;
        mix(4, BLOCK);
        sends.lent = 0;
    }
    fill(4, BLOCK, 1);
}

static void test_sends_into_the_buses(void)
{
    static q31 sent_l[BLOCK], sent_r[BLOCK];
    start(4);
    settle_sends(1);
    const uint32_t after = seed;
    for (unsigned i = 0; i < BLOCK; i++) {
        bus[0][0][i] = bus[0][1][i] = 0;
    }
    sends.lent = 1;
    mix(4, BLOCK);
    sends.lent = 0;
    for (unsigned i = 0; i < BLOCK; i++) {
        sent_l[i] = out_l[i];
        sent_r[i] = out_r[i];
    }
    const int16_t *pan = mixer_pan_gain[20 + MIXER_PAN_MAX];
    const int64_t g = mixer_level_gain[70] >> 16;
    for (unsigned i = 0; i < BLOCK; i++) {
        const int64_t v = (int16_t)(track_data[1][i] >> 16);
        for (unsigned side = 0; side < 2u; side++) {
            const int64_t gain = (q31_mul_q15(mixer_level_gain[69], pan[side]) + 0x8000) >> 16;
            int64_t w = v * ((gain * g) >> 15);
            w = w > 0x1FFFFFFF ? 0x1FFFFFFF : w < -0x20000000 ? -0x20000000 : w;
            CHECK_EQ_I(bus[0][side][i], (q31)(w * 4));
        }
    }
    start(4); /* the same with no sends lent: the same mix */
    settle_sends(0);
    CHECK_EQ_I(seed, after);
    mix(4, BLOCK);
    for (unsigned i = 0; i < BLOCK; i++) {
        CHECK_EQ_I(out_l[i], sent_l[i]);
        CHECK_EQ_I(out_r[i], sent_r[i]);
    }
}

int main(void)
{
    test_print("test_mixer\n");
    RUN(test_defaults_are_the_sum);
    RUN(test_with_the_tape);
    RUN(test_levels_and_pans_against_reference);
    RUN(test_constant_power);
    RUN(test_pan_and_saturation);
    RUN(test_ramp);
    RUN(test_choosing);
    RUN(test_in_place);
    RUN(test_save_and_load);
    RUN(test_sends_saved);
    RUN(test_stereo_pairs);
    RUN(test_sends_into_the_buses);
    RUN(test_block_size_invariance_and_golden);
    return test_summary();
}
