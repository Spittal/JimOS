/*
 * The delay (M5, docs/plans/m5-effects.md): a stereo delay whose time glides like tape.
 *
 * Per frame, for each side (x the input, silence if the slot has none):
 *
 *   w      the line read at the delay now, d frames back, interpolated linearly between the two words around it
 *   l      tone: a one-pole lowpass on w                    about 1 kHz (tone 0) to open (tone max)
 *   f      the feedback's source: l moved towards the other side's l by `pingpong` (ping-pong; both sides by the same
 *          amount, one multiply)
 *   store  x + clip(f * feedback)                           clip: q31_soft_clip of 2/3 its input, unity when quiet,
 *                                                           so loud repeats round off rather than wrap (tape-like)
 *          held, it is the raw w instead (hold: crossfaded by a glide): the loop repeats exactly, the input shut out
 *   out    x + mix (l - x)                                  q31_crossfade
 *
 * The time: the target from the time control (10 ms x 200^v) or, with sync on and a clock, a division of the beat,
 * rounded to a whole frame (once there, no interpolation: the usual case, settled, runs a cheaper loop, run_side).
 * The delay glides to it, 1/2048 of the way a frame but never more than half a frame a frame: turning time bends the
 * pitch, up to half an octave down or up, as a tape's speed would (the OP-1 delay's "speed", guide v2.2 p54). Wow
 * adds a 0.6 Hz sine of up to 128 frames (3 ms) to it.
 *
 * Memory: the line is a ring of 32-bit words in bulk (SDRAM on the unit), each a frame: left and right as two Q15
 * halves, rounded and saturated. The time is at least 441 frames, so a 16-frame sub-block's reads were all written by
 * earlier ones: each sub-block reads the run of words its 16 frames need in one burst (jim/dsp/ring.h) into fast
 * memory (the host's audio_scratch, or the end of bulk if there is none), works there, and writes its 16 words in a
 * second burst. Less bulk than asked: a shorter longest time; none: the input passes through unchanged.
 *
 * Every other control glides per sample (one-pole, 1/128 of the way a frame, as the drive's), so the output is the
 * same whatever the host's block size. Fixed point (jim/dsp/fixed.h): Q31 signal, no 64-bit arithmetic, no floats.
 */
#include "jim/engines/delay.h"

#include <stddef.h>

#include "jim/dsp/osc_sine.h"
#include "jim/dsp/ring.h"

#define SUB 16u            /* frames a burst */
#define SPAN_MAX 32u       /* words a sub-block reads: at most 16 + 16 x 0.51 + 2 = 26 (time falling fastest) */
#define SCRATCH_WORDS (SUB + SPAN_MAX + SUB)
#define FRAC_BITS 12       /* the delay in frames, Q20.12 */
#define TIME_MIN_FRAMES 441u    /* 10 ms */
#define TIME_MAX_FRAMES 88200u  /* 2 s */
#define WOW_FRAMES 128u         /* the wobble's depth at wow max: 2.9 ms */
#define WOW_INCREMENT 58434u    /* 0.6 Hz as a phase increment (2^32 x 0.6 / 44100) */
#define MARGIN (WOW_FRAMES + 4u) /* words beyond the longest time: the wobble, the interpolation, rounding */
#define LOG2_TIME_MIN_Q12 1362145 /* log2(441 x 4096), Q16 */
#define TIME_PER_STEP 31309       /* log2(200) / 16, Q16: v times it >> 11 is v x log2(200) >> 15 */
#define GLIDE_SHIFT 11         /* the time's glide: 1/2048 of the way a frame */
#define GLIDE_MOST 2048        /* and at most half a frame a frame (Q12) */
#define SMOOTH_SHIFT 7         /* every other control: 1/128 of the way a frame */
#define TONE_DARK 4260         /* the lowpass's coefficient at tone 0: a = 0.13, a cutoff near 1 kHz */
#define FEEDBACK_TOP 2104533975 /* 0.98 in Q31 */
#define TWO_THIRDS 1431655765   /* Q31 */

static const q31 silence[SUB]; /* the input when the slot has none */
static const char *const sync_choices[] = { "off", "1/16", "1/8", "1/8.", "1/4", "1/4.", "1/2", "1 bar", NULL };
#define SYNC_STEPS 7 /* the divisions, after "off" */
static const uint8_t sync_ticks[SYNC_STEPS] = { 24, 48, 72, 96, 144, 192, 0 /* a bar: beats_per_bar x 96 */ };

typedef struct glider {
    q31 value, target; /* 0..Q31_MAX */
} glider;

typedef struct delay_state {
    jim_ring ring;             /* null data: no bulk, the input passes through */
    int32_t *scratch;          /* SCRATCH_WORDS of fast memory: positions, the read burst, the write burst */
    const jim_clock *clock;    /* null: no clock, sync off */
    uint32_t time;             /* the delay now, frames Q12, gliding */
    uint32_t time_target;
    uint32_t time_free;        /* what the time control asks */
    uint32_t time_longest;     /* what the ring holds */
    glider feedback, tone, mix, pingpong, wow, hold;
    q31 low_l, low_r;          /* the tone's lowpass */
    jim_phase wow_phase;
    uint8_t sync;              /* 0 off, else 1 + an index into sync_ticks */
    uint8_t holding;
} delay_state;

/* ---- exp2 (as the drumsynth's: a 33-point table, interpolated) ---- */

/* 2^(k/32) x 2^30 for k = 0..32. */
static const uint32_t exp2_table[33] = {
    1073741824, 1097253708, 1121280436, 1145833280, 1170923762, 1196563654, 1222764986, 1249540052, 1276901417,
    1304861917, 1333434672, 1362633090, 1392470869, 1422962010, 1454120821, 1485961921, 1518500250, 1551751076,
    1585730000, 1620452965, 1655936265, 1692196547, 1729250827, 1767116489, 1805811301, 1845353420, 1885761398,
    1927054196, 1969251188, 2012372174, 2056437387, 2101467502, 2147483648u,
};

/* 2^(x / 65536) as an integer, x in [0, 31 << 16) (within 6e-5). */
static uint32_t exp2_u32(int32_t x)
{
    x = x < 0 ? 0 : x > (31 << 16) - 1 ? (31 << 16) - 1 : x;
    uint32_t f = (uint32_t)x & 0xFFFFu, i = f >> 11, r = f & 2047u;
    uint32_t v = exp2_table[i] + ((((exp2_table[i + 1u] - exp2_table[i]) >> 5) * r) >> 6);
    uint32_t octave = (uint32_t)x >> 16;
    return octave >= 30u ? v << (octave - 30u) : v >> (30u - octave);
}

/* ---- the controls ---- */

/* A choice's index from its value: the host sends i * Q15_MAX / (n - 1) for the i-th of n (jim/module.h). */
static uint32_t choice(q15 v, uint32_t n)
{
    return ((uint32_t)v * (n - 1u) + 16384u) >> 15;
}

/* The target time: the control's, or the clock's division when sync is on and there is a clock; halved until it fits.
 * Main loop or audio path (the clock moves): multiplies and shifts only. */
static void aim(delay_state *s)
{
    uint32_t t = s->time_free;
    const jim_clock *c = s->clock;
    if (s->sync != 0u && c != NULL && c->frames_per_tick_q16 != 0u) {
        uint32_t ticks = sync_ticks[s->sync - 1u];
        ticks = ticks != 0u ? ticks : (uint32_t)(c->beats_per_bar != 0u ? c->beats_per_bar : 4u) * JIM_PPQN;
        uint32_t per_tick = c->frames_per_tick_q16 >> 4; /* Q12; at 40 BPM 689 frames, so x 384 ticks fits */
        per_tick = per_tick < (1u << 21) ? per_tick : (1u << 21) - 1u;
        t = per_tick * ticks;
        while (t > s->time_longest) {
            t >>= 1;
        }
    }
    t = t < (TIME_MIN_FRAMES << FRAC_BITS) ? TIME_MIN_FRAMES << FRAC_BITS : t;
    t = t < s->time_longest ? t : s->time_longest;
    s->time_target = (t + (1u << (FRAC_BITS - 1))) & ~((1u << FRAC_BITS) - 1u); /* a whole frame: once there, no
                                                                                  * interpolation */
}

static q15 squared(q15 v)
{
    return q31_to_q15(q15_mul_q31(v, v));
}

static void set_param(delay_state *s, uint8_t index, q15 v)
{
    v = v < 0 ? 0 : v;
    switch (index) {
    case JIM_DELAY_PARAM_TIME:
        s->time_free = exp2_u32(LOG2_TIME_MIN_Q12 + ((v * TIME_PER_STEP) >> 11));
        aim(s);
        break;
    case JIM_DELAY_PARAM_FEEDBACK: /* 0..0.98, times the clip's 2/3 */
        s->feedback.target = q31_mul_q31(q31_mul_q31(q15_to_q31(v), FEEDBACK_TOP), TWO_THIRDS);
        break;
    case JIM_DELAY_PARAM_TONE:
        s->tone.target = q15_to_q31((q15)(TONE_DARK + q31_to_q15(q15_mul_q31(squared(v), Q15_MAX - TONE_DARK))));
        break;
    case JIM_DELAY_PARAM_MIX: s->mix.target = q15_to_q31(v); break;
    case JIM_DELAY_PARAM_SYNC:
        s->sync = (uint8_t)choice(v, SYNC_STEPS + 1u);
        aim(s);
        break;
    case JIM_DELAY_PARAM_PINGPONG: s->pingpong.target = q15_to_q31(v); break;
    case JIM_DELAY_PARAM_WOW: s->wow.target = q15_to_q31(v); break;
    default: break;
    }
}

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    delay_state *s = state;
    s->clock = config->transport ? &config->transport->state->clock : NULL;
    uint32_t words = config->bulk != NULL ? config->bulk_bytes / sizeof(int32_t) : 0u;
    words = words < jim_engine_delay.bulk_size / sizeof(int32_t) ? words : jim_engine_delay.bulk_size / sizeof(int32_t);
    int32_t *bulk = config->bulk;
    if (config->audio_scratch != NULL && config->audio_scratch_bytes >= SCRATCH_WORDS * sizeof(int32_t)) {
        s->scratch = config->audio_scratch;
    } else if (words >= SCRATCH_WORDS) {
        words -= SCRATCH_WORDS; /* no fast scratch: the end of bulk instead (slower, the same bits) */
        s->scratch = bulk + words;
    }
    if (s->scratch != NULL && words >= TIME_MIN_FRAMES + MARGIN + 1u) {
        jim_ring_init(&s->ring, bulk, words);
        s->time_longest = (words - MARGIN) << FRAC_BITS;
    }
    for (uint8_t i = 0; i < JIM_PARAM_COUNT; i++) {
        if (jim_engine_delay.params[i].name != NULL) {
            set_param(s, i, jim_engine_delay.params[i].initial);
        }
    }
    /* Start at the initial values, not gliding up from zero. */
    s->time = s->time_target;
    s->feedback.value = s->feedback.target;
    s->tone.value = s->tone.target;
    s->mix.value = s->mix.target;
    s->pingpong.value = s->pingpong.target;
    s->wow.value = s->wow.target;
}

static void handle_event(void *state, const jim_event *event)
{
    delay_state *s = state;
    if (event->type == JIM_EVENT_PARAM) {
        set_param(s, event->param, event->value);
    } else if (event->type == JIM_EVENT_TAP && event->param == JIM_DELAY_TAP_HOLD) {
        s->holding = (uint8_t)!s->holding;
        s->hold.target = s->holding ? Q31_MAX : 0;
    }
}

/* ---- the sound ---- */

JIM_INLINE q31 glide(q31 value, q31 target)
{
    return value + ((target - value) >> SMOOTH_SHIFT);
}

/* The time's glide: an exponential approach, at most GLIDE_MOST a frame, landing exactly. */
JIM_INLINE uint32_t glide_time(uint32_t time, uint32_t target)
{
    int32_t diff = (int32_t)(target - time);
    int32_t step = diff >> GLIDE_SHIFT;
    step = step > GLIDE_MOST ? GLIDE_MOST : step < -GLIDE_MOST ? -GLIDE_MOST : step;
    step = (step == 0 || step == -1) ? diff : step; /* within half a frame: there */
    return time + (uint32_t)step;
}

JIM_INLINE q31 left_of(int32_t word)
{
    return (q31)((uint32_t)word & 0xFFFF0000u);
}

JIM_INLINE q31 right_of(int32_t word)
{
    return (q31)((uint32_t)word << 16);
}

JIM_INLINE int32_t pack(q31 l, q31 r)
{
    return (int32_t)(((uint32_t)(uint16_t)q31_to_q15(l) << 16) | (uint16_t)q31_to_q15(r));
}

/* y += (x - y) a: the tone's one-pole lowpass. */
JIM_INLINE q31 lowpass(q31 y, q31 x, q31 a)
{
    return q31_add_sat(y, q31_mul_q31(q31_sub_sat(x, y), a));
}

/* How far a side moves towards the other: amount (b - a), at half scale and doubled as q31_crossfade does. */
JIM_INLINE q31 swing(q31 a, q31 b, q31 amount)
{
    q31 half = q31_mul_q31((b >> 1) - (a >> 1), amount);
    return q31_add_sat(half, half);
}

/* A repeat: the source times the feedback (which holds 2/3 for the clip), soft-clipped: unity when quiet, rounding
 * off loud repeats (q31_soft_clip is 1.5g - 0.5g^3). */
JIM_INLINE q31 repeat(q31 source, q31 feedback)
{
    return q31_soft_clip(q31_mul_q31(source, feedback));
}

/* The general case: anything gliding, ping-pong, hold or wow on. */
static void run_general(delay_state *s, const q31 *in_l, const q31 *in_r, q31 *out_l, q31 *out_r, uint32_t n)
{
    uint32_t *position = (uint32_t *)s->scratch; /* the delay at each frame, Q12 */
    int32_t *read = s->scratch + SUB;
    int32_t *write = s->scratch + SUB + SPAN_MAX;

    /* Where each frame reads: the time's glide and the wobble. */
    uint32_t time = s->time;
    jim_phase phase = s->wow_phase;
    q31 wow = s->wow.value;
#pragma GCC unroll 1
    for (uint32_t i = 0; i < n; i++) {
        time = glide_time(time, s->time_target);
        wow = glide(wow, s->wow.target);
        q31 wobble = q31_mul_q31(jim_sine_at(phase), wow) >> (31 - 7 - FRAC_BITS); /* +-WOW_FRAMES, Q12 */
        position[i] = time + (uint32_t)wobble;
        phase += WOW_INCREMENT;
    }
    s->time = time;
    s->wow_phase = phase;
    s->wow.value = wow;

    /* One burst: frame i reads the words (i - D_i - 1, i - D_i) relative to the head, a run that only moves forward. */
    uint32_t first = position[0] >> FRAC_BITS, last = position[n - 1u] >> FRAC_BITS;
    uint32_t span = n + first - last + 1u;
    span = span < SPAN_MAX ? span : SPAN_MAX; /* never: the glide is at most half a frame a frame */
    jim_ring_get(&s->ring, first + 1u, read, span);

    q31 feedback = s->feedback.value, tone = s->tone.value, mix = s->mix.value;
    q31 pingpong = s->pingpong.value, hold = s->hold.value;
    q31 low_l = s->low_l, low_r = s->low_r;
#pragma GCC unroll 1
    for (uint32_t i = 0; i < n; i++) {
        q31 x_l = in_l[i], x_r = in_r[i]; /* read before out[i] is written: in place is allowed (ADR 0007) */
        feedback = glide(feedback, s->feedback.target);
        tone = glide(tone, s->tone.target);
        mix = glide(mix, s->mix.target);
        pingpong = glide(pingpong, s->pingpong.target);
        hold = glide(hold, s->hold.target);

        uint32_t at = first - (position[i] >> FRAC_BITS) + i; /* the older word of the two */
        q31 fraction = (q31)((position[i] & ((1u << FRAC_BITS) - 1u)) << (31 - FRAC_BITS));
        int32_t older = read[at], newer = read[at + 1u];
        q31 w_l = q31_crossfade(left_of(newer), left_of(older), fraction);
        q31 w_r = q31_crossfade(right_of(newer), right_of(older), fraction);

        low_l = lowpass(low_l, w_l, tone);
        low_r = lowpass(low_r, w_r, tone);

        /* Ping-pong: each side's source moves towards the other's by the same amount, one multiply for both. */
        q31 cross = swing(low_l, low_r, pingpong);
        q31 store_l = q31_add_sat(x_l, repeat(q31_add_sat(low_l, cross), feedback));
        q31 store_r = q31_add_sat(x_r, repeat(q31_sub_sat(low_r, cross), feedback));
        if (hold != 0) { /* (0 gives the same bits: skipped for speed) */
            q31 raw = swing(w_l, w_r, pingpong);
            store_l = q31_crossfade(store_l, q31_add_sat(w_l, raw), hold);
            store_r = q31_crossfade(store_r, q31_sub_sat(w_r, raw), hold);
        }
        write[i] = pack(store_l, store_r);

        out_l[i] = q31_crossfade(x_l, low_l, mix);
        out_r[i] = q31_crossfade(x_r, low_r, mix);
    }
    jim_ring_put(&s->ring, write, n);
    s->feedback.value = feedback;
    s->tone.value = tone;
    s->mix.value = mix;
    s->pingpong.value = pingpong;
    s->hold.value = hold;
    s->low_l = low_l;
    s->low_r = low_r;
}

/*
 * The usual case, everything settled: the time on a whole frame, no wobble, no ping-pong, no hold. Each side alone,
 * as the drive does (both at once spill the Blackfin's registers), and the same operations as run_general's, so the
 * same bits: which of the two runs never shows.
 */
static q31 run_side(const int32_t *read, int left, const q31 *in, q31 *out, int32_t *write, q31 low, q31 feedback,
                    q31 tone, q31 mix, uint32_t n)
{
#pragma GCC unroll 1
    for (uint32_t i = 0; i < n; i++) {
        q31 x = in[i];
        q31 w = left ? left_of(read[i + 1u]) : right_of(read[i + 1u]);
        low = lowpass(low, w, tone);
        uint32_t half = (uint16_t)q31_to_q15(q31_add_sat(x, repeat(low, feedback)));
        write[i] = left ? (int32_t)(half << 16) : (int32_t)((uint32_t)write[i] | half);
        out[i] = q31_crossfade(x, low, mix);
    }
    return low;
}

JIM_INLINE int settled(const glider *g)
{
    return ((g->target - g->value) >> SMOOTH_SHIFT) == 0; /* a glide step changes nothing */
}

/* A sub-block of n <= SUB frames. */
static void run(delay_state *s, const q31 *in_l, const q31 *in_r, q31 *out_l, q31 *out_r, uint32_t n)
{
    if (s->time != s->time_target || s->wow.value != 0 || s->wow.target != 0 || s->pingpong.value != 0 ||
        s->pingpong.target != 0 || s->hold.value != 0 || s->hold.target != 0 || !settled(&s->feedback) ||
        !settled(&s->tone) || !settled(&s->mix)) {
        run_general(s, in_l, in_r, out_l, out_r, n);
        return;
    }
    int32_t *read = s->scratch + SUB;
    int32_t *write = s->scratch + SUB + SPAN_MAX;
    uint32_t delay = s->time >> FRAC_BITS; /* whole: its fraction is 0 */
    jim_ring_get(&s->ring, delay + 1u, read, n + 1u);
    s->low_l = run_side(read, 1, in_l, out_l, write, s->low_l, s->feedback.value, s->tone.value, s->mix.value, n);
    s->low_r = run_side(read, 0, in_r, out_r, write, s->low_r, s->feedback.value, s->tone.value, s->mix.value, n);
    jim_ring_put(&s->ring, write, n);
    s->wow_phase += WOW_INCREMENT * n;
}

static void process(void *state, const q31 *in_l, const q31 *in_r, q31 *out_l, q31 *out_r, uint32_t frames)
{
    delay_state *s = state;
    if (s->ring.data == NULL) { /* no bulk: the input as it comes */
        for (uint32_t i = 0; i < frames; i++) {
            out_l[i] = in_l != NULL ? in_l[i] : 0;
            out_r[i] = in_r != NULL ? in_r[i] : 0;
        }
        return;
    }
    if (s->sync != 0u && s->clock != NULL) {
        aim(s); /* the clock moves between blocks */
    }
    for (uint32_t done = 0; done < frames; done += SUB) {
        uint32_t n = frames - done < SUB ? frames - done : SUB;
        run(s, in_l != NULL ? in_l + done : silence, in_r != NULL ? in_r + done : silence, out_l + done, out_r + done,
            n);
    }
}

const jim_module jim_engine_delay = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_EFFECT,
    .id = "org.jimos.delay",
    .name = "delay",
    .flags = JIM_FLAG_TAIL,
    .state_size = sizeof(delay_state),
    .state_align = _Alignof(delay_state),
    .bulk_size = (TIME_MAX_FRAMES + MARGIN + SCRATCH_WORDS) * sizeof(int32_t), /* 345 KB: 2 s, and the scratch's room */
    /* the effects list (ABI 5): time on blue, feedback on green, the mix on white (the owner: as the drive's) */
    .listed = { JIM_DELAY_PARAM_TIME + 1u, JIM_DELAY_PARAM_FEEDBACK + 1u, JIM_DELAY_PARAM_MIX + 1u },
    .params = {
        [JIM_DELAY_PARAM_TIME] = { "time", 21033 },      /* 300 ms */
        [JIM_DELAY_PARAM_FEEDBACK] = { "feedback", 13400 }, /* 0.4 */
        [JIM_DELAY_PARAM_TONE] = { "tone", 22000 },
        [JIM_DELAY_PARAM_MIX] = { "mix", 11500 },        /* 0.35 */
        [JIM_DELAY_PARAM_SYNC] = { "sync", 0 },
        [JIM_DELAY_PARAM_PINGPONG] = { "ping-pong", 0 },
        [JIM_DELAY_PARAM_WOW] = { "wow", 0 },
    },
    .choices = { [JIM_DELAY_PARAM_SYNC] = sync_choices },
    .taps = { [JIM_DELAY_TAP_HOLD] = "hold" },
    .help = { "turning time bends the pitch, like tape", "hold: repeats what is in the line" },
    .init = init,
    .handle_event = handle_event,
    .process = process,
};
