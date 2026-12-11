/*
 * volume's tests (E345): what each control does, measured against the exact figure; that a turn glides rather than
 * steps; the same sound whatever the host's block size; and a golden hash of a passage with every control moving.
 *
 * The input is two sines, 440 Hz left and 1 kHz right at -6 dBFS, so left and right differ and the width shows.
 * The golden hash changes only on purpose: render, listen, look at the levels, then update GOLDEN_MOVES and say why
 * in the commit message.
 */
#include "jim/engines/volume.h"
#include "jim/dsp/osc_sine.h"
#include "support/test.h"

#define GOLDEN_MOVES 0xcf8c2d92u

static uint64_t memory[32];

static void *fresh(void)
{
    CHECK(jim_engine_volume.state_size <= sizeof memory);
    for (uint32_t i = 0; i < sizeof memory / sizeof memory[0]; i++) {
        memory[i] = 0;
    }
    const jim_module_config config = { .max_frames = 64u };
    jim_engine_volume.init(memory, &config);
    return memory;
}

/* The two sines, frames [at, at + n). */
static void sines(q31 *left, q31 *right, uint32_t at, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        left[i] = jim_sine_at((at + i) * 42852281u) >> 1; /* 2^32 x 440 / 44100 */
        right[i] = jim_sine_at((at + i) * 97391549u) >> 1; /* 1 kHz */
    }
}

/* A parameter's value on the page's grid of 0-100, as the host sends it. */
static void set(void *s, uint8_t param, int32_t step)
{
    const jim_event e = { 0, JIM_EVENT_PARAM, 0, 0, param, (q15)(step * Q15_MAX / 100) };
    jim_engine_volume.handle_event(s, &e);
}

static void set_choice(void *s, uint8_t param, int32_t choice, int32_t of)
{
    const jim_event e = { 0, JIM_EVENT_PARAM, 0, 0, param, (q15)(choice * Q15_MAX / (of - 1)) };
    jim_engine_volume.handle_event(s, &e);
}

static int32_t distance(q31 a, q31 b)
{
    const int32_t d = (a >> 1) - (b >> 1);
    return d < 0 ? -d : d; /* half scale: never overflows */
}

/* Runs the input through for `frames` (past every glide), then calls `check` on a block of the result. */
typedef void (*checker)(const q31 *in_l, const q31 *in_r, const q31 *l, const q31 *r, uint32_t n);

static void settled(void *s, checker check)
{
    static q31 in_l[64], in_r[64], l[64], r[64];
    for (uint32_t at = 0; at < 64u * 40u; at += 64) {
        sines(in_l, in_r, at, 64);
        jim_engine_volume.process(s, in_l, in_r, l, r, 64);
        if (at >= 64u * 36u) { /* past any glide: a full-scale one snaps on after about 2130 frames */
            check(in_l, in_r, l, r, 64);
        }
    }
}

static void as_it_came(const q31 *in_l, const q31 *in_r, const q31 *l, const q31 *r, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        CHECK_EQ_I(l[i], in_l[i]);
        CHECK_EQ_I(r[i], in_r[i]);
    }
}

static void anything(const q31 *in_l, const q31 *in_r, const q31 *l, const q31 *r, uint32_t n)
{
    (void)in_l;
    (void)in_r;
    (void)l;
    (void)r;
    (void)n;
}

/* As it starts, and when turned away and back, the sound passes bit for bit; also in place. */
static void passes_bit_for_bit(void)
{
    void *s = fresh();
    settled(s, as_it_came);
    set(s, VOLUME_PARAM_GAIN, 40);
    set(s, VOLUME_PARAM_BALANCE, 80);
    set(s, VOLUME_PARAM_WIDTH, 70);
    settled(s, anything);
    set(s, VOLUME_PARAM_GAIN, 76);
    set(s, VOLUME_PARAM_BALANCE, 50);
    set(s, VOLUME_PARAM_WIDTH, 50);
    settled(s, as_it_came);
    static q31 in_l[64], in_r[64], l[64], r[64];
    sines(in_l, in_r, 0, 64);
    sines(l, r, 0, 64);
    jim_engine_volume.process(s, l, r, l, r, 64); /* in place */
    as_it_came(in_l, in_r, l, r, 64);
}

/* Gain at grid step `step`: the output over the input, measured at the peaks, against 10^(dB / 20). */
static int32_t expected_ratio_q24;

static void ratio_matches(const q31 *in_l, const q31 *in_r, const q31 *l, const q31 *r, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        if (in_l[i] > (1 << 28) || in_l[i] < -(1 << 28)) { /* well away from zero: the ratio is exact enough */
            const int32_t want = (int32_t)(((int64_t)in_l[i] * expected_ratio_q24) >> 24);
            CHECK(distance(l[i], want) < (want < 0 ? -want : want) / 1000 + 8); /* within 0.2 % (0.02 dB) */
        }
        if (in_r[i] > (1 << 28) || in_r[i] < -(1 << 28)) {
            const int32_t want = (int32_t)(((int64_t)in_r[i] * expected_ratio_q24) >> 24);
            CHECK(distance(r[i], want) < (want < 0 ? -want : want) / 1000 + 8);
        }
    }
}

static void silent(const q31 *in_l, const q31 *in_r, const q31 *l, const q31 *r, uint32_t n)
{
    (void)in_l;
    (void)in_r;
    for (uint32_t i = 0; i < n; i++) {
        CHECK_EQ_I(l[i], 0);
        CHECK_EQ_I(r[i], 0);
    }
}

/* Clipped at full scale, never wrapped. */
static void saturates(const q31 *in_l, const q31 *in_r, const q31 *l, const q31 *r, uint32_t n)
{
    q31 top = 0;
    for (uint32_t i = 0; i < n; i++) {
        CHECK((in_l[i] > 0) == (l[i] > 0) || in_l[i] == 0);
        CHECK((in_r[i] > 0) == (r[i] > 0) || in_r[i] == 0);
        top = l[i] > top ? l[i] : top;
    }
    CHECK(top == Q31_MAX);
}

static void the_gain(void)
{
    void *s = fresh();
    set(s, VOLUME_PARAM_GAIN, 70); /* -4.8 dB: 0.57544 */
    expected_ratio_q24 = 9654280;
    settled(s, ratio_matches);
    set(s, VOLUME_PARAM_GAIN, 1); /* -60 dB: 0.001 */
    expected_ratio_q24 = 16777;
    settled(s, ratio_matches);
    set(s, VOLUME_PARAM_GAIN, 88); /* +6 dB: 1.99526 */
    expected_ratio_q24 = 33474947;
    settled(s, ratio_matches);
    set(s, VOLUME_PARAM_GAIN, 100); /* +12 dB on -6 dBFS: clipped at the peaks */
    settled(s, saturates);
    set(s, VOLUME_PARAM_GAIN, 0);
    settled(s, silent);
}

/* +12 dB on a quieter sound: 3.98107, the top. */
static void the_top(void)
{
    static q31 in_l[64], in_r[64], l[64], r[64];
    void *s = fresh();
    set(s, VOLUME_PARAM_GAIN, 100);
    for (uint32_t at = 0; at < 64u * 40u; at += 64) {
        sines(in_l, in_r, at, 64);
        for (uint32_t i = 0; i < 64; i++) {
            in_l[i] >>= 3; /* -24 dBFS */
            in_r[i] >>= 3;
        }
        jim_engine_volume.process(s, in_l, in_r, l, r, 64);
        if (at >= 64u * 36u) { /* past any glide: a full-scale one snaps on after about 2130 frames */
            expected_ratio_q24 = 66791300;
            for (uint32_t i = 0; i < 64; i++) {
                if (in_l[i] > (1 << 25) || in_l[i] < -(1 << 25)) {
                    const int32_t want = (int32_t)(((int64_t)in_l[i] * expected_ratio_q24) >> 24);
                    CHECK(distance(l[i], want) < (want < 0 ? -want : want) / 1000 + 8);
                }
            }
        }
    }
}

static void left_silent_right_as_it_came(const q31 *in_l, const q31 *in_r, const q31 *l, const q31 *r, uint32_t n)
{
    (void)in_l;
    for (uint32_t i = 0; i < n; i++) {
        CHECK_EQ_I(l[i], 0);
        CHECK_EQ_I(r[i], in_r[i]);
    }
}

static void left_half(const q31 *in_l, const q31 *in_r, const q31 *l, const q31 *r, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        CHECK(distance(l[i], in_l[i] / 2) < (1 << 16)); /* the balance's factor is Q15 */
        CHECK_EQ_I(r[i], in_r[i]);
    }
}

static void the_balance(void)
{
    void *s = fresh();
    set(s, VOLUME_PARAM_BALANCE, 100);
    settled(s, left_silent_right_as_it_came);
    set(s, VOLUME_PARAM_BALANCE, 75); /* right 50: the left at half */
    settled(s, left_half);
}

/* Width 0 %: both the mid, within the 1 LSB the halving loses. */
static void mono(const q31 *in_l, const q31 *in_r, const q31 *l, const q31 *r, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        const q31 mid = (in_l[i] >> 1) + (in_r[i] >> 1);
        CHECK(distance(l[i], mid) <= 1);
        CHECK(distance(r[i], l[i]) <= 1);
    }
}

/* Width 200 %: the side doubled, l + s and r - s with s = (l - r) / 2. */
static void wide(const q31 *in_l, const q31 *in_r, const q31 *l, const q31 *r, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        const int64_t side = ((int64_t)in_l[i] - in_r[i]) / 2;
        int64_t want_l = in_l[i] + side, want_r = in_r[i] - side;
        want_l = want_l > Q31_MAX ? Q31_MAX : want_l < Q31_MIN ? Q31_MIN : want_l;
        want_r = want_r > Q31_MAX ? Q31_MAX : want_r < Q31_MIN ? Q31_MIN : want_r;
        CHECK(distance(l[i], (q31)want_l) < 4);
        CHECK(distance(r[i], (q31)want_r) < 4);
    }
}

static void the_width(void)
{
    void *s = fresh();
    set(s, VOLUME_PARAM_WIDTH, 0);
    settled(s, mono);
    set(s, VOLUME_PARAM_WIDTH, 100);
    settled(s, wide);
}

static void flipped_left(const q31 *in_l, const q31 *in_r, const q31 *l, const q31 *r, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        CHECK(distance(l[i], -in_l[i]) < 4);
        CHECK_EQ_I(r[i], in_r[i]);
    }
}

static void flipped_both(const q31 *in_l, const q31 *in_r, const q31 *l, const q31 *r, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        CHECK(distance(l[i], -in_l[i]) < 4);
        CHECK(distance(r[i], -in_r[i]) < 4);
    }
}

static void the_polarity(void)
{
    void *s = fresh();
    set_choice(s, VOLUME_PARAM_INVERT, VOLUME_INVERT_LEFT, 4);
    settled(s, flipped_left);
    set_choice(s, VOLUME_PARAM_INVERT, VOLUME_INVERT_BOTH, 4);
    settled(s, flipped_both);
    set_choice(s, VOLUME_PARAM_INVERT, VOLUME_INVERT_OFF, 4);
    settled(s, as_it_came);
}

/* A turn glides: from silence to +12 dB on a steady level, no sample moves more than 1/64 of the step's size, and the
 * level gets there within 30 ms. */
static void no_zipper(void)
{
    static q31 in_l[64], in_r[64], l[64], r[64];
    void *s = fresh();
    set(s, VOLUME_PARAM_GAIN, 0);
    const q31 steady = 1 << 27; /* -24 dBFS; at +12 dB, 0.25 */
    for (uint32_t i = 0; i < 64; i++) {
        in_l[i] = in_r[i] = steady;
    }
    for (uint32_t b = 0; b < 40; b++) { /* down to silence, gliding */
        jim_engine_volume.process(s, in_l, in_r, l, r, 64);
    }
    CHECK_EQ_I(l[63], 0);
    set(s, VOLUME_PARAM_GAIN, 100);
    q31 last = 0;
    int32_t worst = 0;
    for (uint32_t b = 0; b < 21; b++) { /* 1344 frames, 30 ms */
        jim_engine_volume.process(s, in_l, in_r, l, r, 64);
        for (uint32_t i = 0; i < 64; i++) {
            const int32_t d = l[i] - last;
            worst = d > worst ? d : worst;
            CHECK(d >= 0);
            last = l[i];
        }
    }
    CHECK(worst < (1 << 29) / 64);
    CHECK(distance(last, 534330399) < 534330399 / 1000); /* 2^27 x 3.98107 */
}

/* No input (an empty slot): silence out, whatever the settings. */
static void no_input(void)
{
    static q31 l[64], r[64];
    void *s = fresh();
    set(s, VOLUME_PARAM_GAIN, 100);
    set(s, VOLUME_PARAM_WIDTH, 100);
    for (uint32_t i = 0; i < 64; i++) {
        l[i] = r[i] = 12345;
    }
    jim_engine_volume.process(s, 0, 0, l, r, 64);
    for (uint32_t i = 0; i < 64; i++) {
        CHECK_EQ_I(l[i], 0);
        CHECK_EQ_I(r[i], 0);
    }
}

/* Every control moving: 3136 frames as they start, then all four turned at once (gliding across blocks), then at
 * 6272 turned again, to 9408. 3136 is 49 x 64, so blocks of 1, 49 and 64 all split there. */
static uint32_t render(uint32_t block)
{
    static q31 l[64], r[64];
    void *s = fresh();
    uint32_t hash = TEST_HASH_START;
    for (uint32_t at = 0; at < 3u * 3136u; at += block) {
        if (at == 3136u) {
            set(s, VOLUME_PARAM_GAIN, 90);
            set(s, VOLUME_PARAM_BALANCE, 30);
            set(s, VOLUME_PARAM_WIDTH, 160);
            set_choice(s, VOLUME_PARAM_INVERT, VOLUME_INVERT_RIGHT, 4);
        } else if (at == 6272u) {
            set(s, VOLUME_PARAM_GAIN, 20);
            set(s, VOLUME_PARAM_BALANCE, 50);
            set(s, VOLUME_PARAM_WIDTH, 10);
            set_choice(s, VOLUME_PARAM_INVERT, VOLUME_INVERT_OFF, 4);
        }
        sines(l, r, at, block);
        jim_engine_volume.process(s, l, r, l, r, block);
        hash = test_hash_stereo(hash, l, r, block);
    }
    return hash;
}

static void golden_and_block_size_invariance(void)
{
    const uint32_t reference = render(64);
    if (reference != GOLDEN_MOVES) {
        test_print("volume: golden hash ");
        test_print_hex(reference);
        test_print("\n");
    }
    CHECK(reference == GOLDEN_MOVES);
    CHECK_EQ_I(render(49), reference);
    CHECK_EQ_I(render(1), reference);
}

int main(void)
{
    RUN(passes_bit_for_bit);
    RUN(the_gain);
    RUN(the_top);
    RUN(the_balance);
    RUN(the_width);
    RUN(the_polarity);
    RUN(no_zipper);
    RUN(no_input);
    RUN(golden_and_block_size_invariance);
    return test_summary();
}
