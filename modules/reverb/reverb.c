/*
 * The reverb (M5, docs/plans/m5-effects.md): a four-line feedback delay network (Jot's FDN) mixed by a Hadamard
 * matrix, after a pre-delay and four allpass diffusers in series. A room to a hall.
 *
 *   m      (left + right) / 2, then a one-pole highpass (low cut)
 *   p      the pre-delay: m, 17 frames to 100 ms ago (gliding, interpolated)
 *   d      four Schroeder allpasses in series (210, 158, 561 and 410 frames; 0.75, 0.75, 0.625, 0.625): v = p + g r,
 *          out = r - g v, r the allpass's line v delayed. They smear the input into a dense onset
 *   a_k    line k read (1601, 2053, 2459 and 2953 frames at size 1; x0.25 at size 0), gliding, interpolated
 *   l_k    a one-pole lowpass on a_k (tone: the damping): highs die sooner, as in a room
 *   y_k    l_k times g_k = 2^(-L_k log2(1000) / (RT60 fs)): each pass through a line loses exactly its share of 60 dB
 *          over the decay time
 *   h      H y / 2, H the 4x4 Hadamard matrix: adds and a shift, no multiplies; orthonormal, so the mixing keeps the
 *          energy and the gains alone set the decay
 *   line k gets h_k + d / 2 (signs + - + -), d times the input's gain (0 when frozen)
 *   out    mid (l_0 + l_2) / 4 plus and minus side (l_1 - l_3) / 4 times width: at full width left
 *          (l_0 + l_1 + l_2 - l_3) / 4, right (l_0 - l_1 + l_2 + l_3) / 4 (an impulse's tail: the sides within 1 dB,
 *          correlation under 0.1); then x + mix (wet - x).
 *          About as loud fully wet as dry at a 4 s decay
 *
 * Why an FDN, not Freeverb or a Dattorro plate (the plan): nine lines, each read and written as one burst per
 * 16-frame sub-block (jim/dsp/ring.h: the lines are in bulk, SDRAM on the unit), and the matrix costs no multiplies.
 * Every line is at least 17 frames, so a sub-block's reads were all written by earlier sub-blocks.
 *
 * Freeze: the gains glide to 1, the damping opens and the input's gain to 0: the tail holds.
 *
 * Every control glides per sample (one-pole, 1/128 of the way a frame; the lengths 1/1024, at most 1/8 frame a
 * frame, to a whole frame, so a settled line isn't interpolated), so the output is the same for any block size. All Q31; the lines too, as a tail recirculates for seconds
 * and 16-bit words there would grain. Bulk short of what it asks: no reverb, the input passes through.
 */
#include "jim/engines/reverb.h"

#include <stddef.h>

#include "jim/dsp/ring.h"

#define SUB 16u
#define GLIDING 5u        /* the pre-delay and the four lines */
#define DIFFUSERS 4u
#define SPAN 20u          /* words a gliding line's sub-block reads: at most 16 + 2 + 1 */
#define SCRATCH_WORDS (SPAN + SUB + GLIDING * SUB + DIFFUSERS * SUB) /* 180: 720 bytes */
#define FRAC_BITS 12
#define SMOOTH_SHIFT 7
#define LENGTH_SHIFT 10   /* the lengths' glide */
#define LENGTH_MOST 512   /* at most 1/8 frame a frame (Q12) */
#define PREDELAY_MIN 17u
#define PREDELAY_FRAMES 4410u /* 100 ms */
#define PREDELAY_PER_STEP 551 /* 4410 x 4096 / 32767: a control's v times it is the pre-delay, Q12 */
#define TONE_DARK 6291        /* the damping's coefficient at tone 0: a = 0.192, a corner near 1.5 kHz */
#define LOG2_OCTAVES_PER_FRAME (-793740) /* log2(3 log2(10) / 44100), Q16: -60 dB's octaves over a frame, per second */
#define LOG2_RT60_MIN (-152170)          /* log2(0.2 s), Q16 */
#define RT60_PER_STEP 24195              /* log2(60) / 16, Q16: to 12 s */
#define SIZE_PER_STEP 4                  /* two octaves over the control: v x 4 = v x 2 x 65536 / 32768 */
#define LOG2_LOW_CUT_MIN 1477505         /* log2(2 pi 20 / 44100 x 2^31), Q16: the highpass's coefficient at 20 Hz */
#define LOW_CUT_PER_STEP 19021           /* log2(25) / 16, Q16: to 500 Hz */

static const q31 silence[SUB]; /* the input when the slot has none */
static const uint16_t diffuser_length[DIFFUSERS] = { 210, 158, 561, 410 };
static const uint16_t line_length[4] = { 1601, 2053, 2459, 2953 };
static const int32_t log2_line_q12[4] = { 1484047, 1507559, 1524620, 1541929 }; /* log2(L x 4096), Q16 */
static const int32_t log2_line[4] = { 697615, 721127, 738188, 755497 };          /* log2(L), Q16 */

/* Bulk: the pre-delay, the diffusers, the lines (each 4 words beyond its longest), then the scratch's room. */
#define PREDELAY_WORDS (PREDELAY_FRAMES + PREDELAY_MIN + 4u)
#define LINES_WORDS (1601u + 2053u + 2459u + 2953u + 4u * 4u)
#define DIFFUSER_WORDS (210u + 158u + 561u + 410u)
#define BULK_WORDS (PREDELAY_WORDS + DIFFUSER_WORDS + LINES_WORDS + SCRATCH_WORDS)

typedef struct glider {
    q31 value, target;
} glider;

typedef struct reverb_state {
    jim_ring gliding[GLIDING];   /* [0] the pre-delay, [1..4] the lines; null data: no reverb */
    jim_ring diffuser[DIFFUSERS];
    int32_t *scratch;            /* SCRATCH_WORDS of fast memory */
    uint32_t length[GLIDING];    /* the delays now, frames Q12, gliding */
    uint32_t length_target[GLIDING];
    glider gain[4];              /* g_k */
    glider damping, low_cut, input, width, mix; /* input: the input's gain, Q31_MAX open, 0 frozen */
    q31 low[4];                  /* the damping's lowpass per line */
    q31 cut;                     /* the low cut's lowpass */
    q31 damping_set, gain_set[4]; /* what the controls ask, while frozen kept here */
    int32_t size_log2;           /* the size's octaves, Q16: -2..0 */
    int32_t rt60_log2;
    uint8_t frozen;
} reverb_state;

/* ---- exp2 (as the drumsynth's: a 33-point table, interpolated) ---- */

static const uint32_t exp2_table[33] = {
    1073741824, 1097253708, 1121280436, 1145833280, 1170923762, 1196563654, 1222764986, 1249540052, 1276901417,
    1304861917, 1333434672, 1362633090, 1392470869, 1422962010, 1454120821, 1485961921, 1518500250, 1551751076,
    1585730000, 1620452965, 1655936265, 1692196547, 1729250827, 1767116489, 1805811301, 1845353420, 1885761398,
    1927054196, 1969251188, 2012372174, 2056437387, 2101467502, 2147483648u,
};

/* 2^(f / 65536) x 2^30 for f in [0, 65536), within 6e-5. */
static uint32_t exp2_fraction(uint32_t f)
{
    uint32_t i = f >> 11, r = f & 2047u;
    return exp2_table[i] + ((((exp2_table[i + 1u] - exp2_table[i]) >> 5) * r) >> 6);
}

/* 2^(x / 65536) as an integer, x in [0, 31 << 16). */
static uint32_t exp2_u32(int32_t x)
{
    x = x < 0 ? 0 : x > (31 << 16) - 1 ? (31 << 16) - 1 : x;
    uint32_t octave = (uint32_t)x >> 16, v = exp2_fraction((uint32_t)x & 0xFFFFu);
    return octave >= 30u ? v << (octave - 30u) : v >> (30u - octave);
}

/* 2^(-e / 65536) in Q31, e >= 0. */
static q31 exp2_q31_down(int32_t e)
{
    if (e <= 0) {
        return Q31_MAX;
    }
    int32_t x = -e;
    int32_t shift = -((x >> 16) + 1);
    uint32_t v = exp2_fraction((uint32_t)x & 0xFFFFu);
    return shift >= 31 ? 0 : (q31)(v >> shift);
}

/* ---- the controls ---- */

static q15 squared(q15 v)
{
    return q31_to_q15(q15_mul_q31(v, v));
}

/* A length rounded to a whole frame: settled, a line is read without interpolating, which would dull the tail a
 * little more on every pass (and a frozen one would fade). */
static uint32_t whole(uint32_t length_q12)
{
    return (length_q12 + (1u << (FRAC_BITS - 1))) & ~((1u << FRAC_BITS) - 1u);
}

/* The lines' lengths and gains from the size and the decay. */
static void shape(reverb_state *s)
{
#pragma GCC unroll 1
    for (unsigned k = 0; k < 4u; k++) {
        s->length_target[k + 1u] = whole(exp2_u32(log2_line_q12[k] + s->size_log2));
        /* log2 of the octaves a pass loses: log2(L) + log2(3 log2(10) / fs) - log2(RT60), then 2^-(2^that) */
        int32_t octaves = (int32_t)exp2_u32(log2_line[k] + s->size_log2 + LOG2_OCTAVES_PER_FRAME - s->rt60_log2 +
                                            (16 << 16));
        s->gain_set[k] = exp2_q31_down(octaves);
        s->gain[k].target = s->frozen ? Q31_MAX : s->gain_set[k];
    }
}

static void freeze(reverb_state *s, int on)
{
    s->frozen = (uint8_t)on;
    for (unsigned k = 0; k < 4u; k++) {
        s->gain[k].target = on ? Q31_MAX : s->gain_set[k];
    }
    s->damping.target = on ? Q31_MAX : s->damping_set;
    s->input.target = on ? 0 : Q31_MAX;
}

static void set_param(reverb_state *s, uint8_t index, q15 v)
{
    v = v < 0 ? 0 : v;
    switch (index) {
    case JIM_REVERB_PARAM_SIZE:
        s->size_log2 = -(2 << 16) + v * SIZE_PER_STEP;
        shape(s);
        break;
    case JIM_REVERB_PARAM_DECAY:
        s->rt60_log2 = LOG2_RT60_MIN + ((v * RT60_PER_STEP) >> 11);
        shape(s);
        break;
    case JIM_REVERB_PARAM_TONE:
        s->damping_set = q15_to_q31((q15)(TONE_DARK + q31_to_q15(q15_mul_q31(squared(v), Q15_MAX - TONE_DARK))));
        s->damping.target = s->frozen ? Q31_MAX : s->damping_set;
        break;
    case JIM_REVERB_PARAM_MIX: s->mix.target = q15_to_q31(v); break;
    case JIM_REVERB_PARAM_PREDELAY:
        s->length_target[0] = whole((PREDELAY_MIN << FRAC_BITS) + (uint32_t)v * PREDELAY_PER_STEP);
        break;
    case JIM_REVERB_PARAM_WIDTH: s->width.target = q15_to_q31(v); break;
    case JIM_REVERB_PARAM_LOW_CUT:
        s->low_cut.target = (q31)exp2_u32(LOG2_LOW_CUT_MIN + ((v * LOW_CUT_PER_STEP) >> 11));
        break;
    default: break;
    }
}

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    reverb_state *s = state;
    int32_t *bulk = config->bulk;
    uint32_t words = bulk != NULL ? config->bulk_bytes / sizeof(int32_t) : 0u;
    if (words >= BULK_WORDS) {
        int32_t *at = bulk;
        jim_ring_init(&s->gliding[0], at, PREDELAY_WORDS);
        at += PREDELAY_WORDS;
        for (unsigned k = 0; k < DIFFUSERS; k++) {
            jim_ring_init(&s->diffuser[k], at, diffuser_length[k]); /* exactly its delay: read, then overwritten */
            at += diffuser_length[k];
        }
        for (unsigned k = 0; k < 4u; k++) {
            jim_ring_init(&s->gliding[k + 1u], at, line_length[k] + 4u);
            at += line_length[k] + 4u;
        }
        s->scratch = config->audio_scratch != NULL && config->audio_scratch_bytes >= SCRATCH_WORDS * sizeof(int32_t)
                         ? config->audio_scratch
                         : at; /* no fast scratch: bulk's end (slower, the same bits) */
    }
    s->input.target = Q31_MAX;
    for (uint8_t i = 0; i < JIM_PARAM_COUNT; i++) {
        if (jim_engine_reverb.params[i].name != NULL) {
            set_param(s, i, jim_engine_reverb.params[i].initial);
        }
    }
    /* Start at the initial values, not gliding up from zero. */
    for (unsigned j = 0; j < GLIDING; j++) {
        s->length[j] = s->length_target[j];
    }
    for (unsigned k = 0; k < 4u; k++) {
        s->gain[k].value = s->gain[k].target;
    }
    s->damping.value = s->damping.target;
    s->low_cut.value = s->low_cut.target;
    s->input.value = s->input.target;
    s->width.value = s->width.target;
    s->mix.value = s->mix.target;
}

static void handle_event(void *state, const jim_event *event)
{
    reverb_state *s = state;
    if (event->type == JIM_EVENT_PARAM) {
        set_param(s, event->param, event->value);
    } else if (event->type == JIM_EVENT_TAP && event->param == JIM_REVERB_TAP_FREEZE) {
        freeze(s, !s->frozen);
    }
}

/* ---- the sound ---- */

/* A glide: 1/128 of the way a frame, landing exactly on the target (so "settled" is "equal"). */
JIM_INLINE q31 glide(q31 value, q31 target)
{
    q31 step = (target - value) >> SMOOTH_SHIFT;
    return (step == 0 || step == -1) ? target : value + step;
}

/* A length's glide: an exponential approach, at most LENGTH_MOST a frame, landing exactly. */
JIM_INLINE uint32_t glide_length(uint32_t length, uint32_t target)
{
    int32_t diff = (int32_t)(target - length);
    int32_t step = diff >> LENGTH_SHIFT;
    step = step > LENGTH_MOST ? LENGTH_MOST : step < -LENGTH_MOST ? -LENGTH_MOST : step;
    step = (step == 0 || step == -1) ? diff : step; /* within 1/4 frame: there */
    return length + (uint32_t)step;
}

/* y += (x - y) a: a one-pole lowpass. */
JIM_INLINE q31 lowpass(q31 y, q31 x, q31 a)
{
    return q31_add_sat(y, q31_mul_q31(q31_sub_sat(x, y), a));
}

/* A diffuser's gain, as shifts: 0.75 for the first two, 0.625 for the others. */
JIM_INLINE q31 diffuser_scale(q31 x, unsigned k)
{
    return k < 2u ? x - (x >> 2) : (x >> 1) + (x >> 3);
}

/*
 * Line j's output for the sub-block into `tap` (n words): frame i reads (i - D_i - 1, i - D_i) relative to the head,
 * interpolated; D glides, at most 1/8 frame a frame. Settled on a whole frame, the words in order: the same bits as
 * interpolating with fraction 0, without it.
 */
static void read_line(reverb_state *s, unsigned j, int32_t *buffer, q31 *tap, uint32_t n)
{
    uint32_t length = s->length[j], target = s->length_target[j];
    if (length == target) {
        jim_ring_get(&s->gliding[j], (length >> FRAC_BITS), tap, n);
        return;
    }
    uint32_t first = glide_length(length, target), last = first;
#pragma GCC unroll 1
    for (uint32_t i = 1; i < n; i++) {
        last = glide_length(last, target);
    }
    uint32_t span = n + (first >> FRAC_BITS) - (last >> FRAC_BITS) + 1u;
    jim_ring_get(&s->gliding[j], (first >> FRAC_BITS) + 1u, buffer, span < SPAN ? span : SPAN);
#pragma GCC unroll 1
    for (uint32_t i = 0; i < n; i++) {
        length = glide_length(length, target);
        uint32_t at = (first >> FRAC_BITS) - (length >> FRAC_BITS) + i;
        q31 fraction = (q31)((length & ((1u << FRAC_BITS) - 1u)) << (31 - FRAC_BITS));
        tap[i] = q31_crossfade(buffer[at + 1u], buffer[at], fraction);
    }
    s->length[j] = length;
}

/* The network's state and its gliding settings, as one sub-block leaves them. */
typedef struct network_state {
    q31 low[4], gain[4], damping, open, width, mix;
} network_state;

/*
 * The network and the output over a sub-block: each line's tap (in `lines`, SUB apart) through its damping and gain,
 * the Hadamard mix plus the diffused input `p` written back there, and the output. `gliding` is a constant at each
 * call: 0 when every setting is settled, which leaves out the glides (no-ops then) and their tests.
 */
JIM_INLINE void network(network_state *t, const reverb_state *s, const q31 *p, int32_t *lines, const q31 *in_l,
                        const q31 *in_r, q31 *out_l, q31 *out_r, uint32_t n, int gliding)
{
    q31 low0 = t->low[0], low1 = t->low[1], low2 = t->low[2], low3 = t->low[3];
    q31 g0 = t->gain[0], g1 = t->gain[1], g2 = t->gain[2], g3 = t->gain[3];
    q31 damping = t->damping, open = t->open, width = t->width, mix = t->mix;
    int32_t *line0 = lines, *line1 = lines + SUB, *line2 = lines + 2u * SUB, *line3 = lines + 3u * SUB;
#pragma GCC unroll 1
    for (uint32_t i = 0; i < n; i++) {
        q31 x_l = in_l[i], x_r = in_r[i]; /* read before out[i] is written: in place is allowed (ADR 0007) */
        if (gliding) {
            g0 = glide(g0, s->gain[0].target);
            g1 = glide(g1, s->gain[1].target);
            g2 = glide(g2, s->gain[2].target);
            g3 = glide(g3, s->gain[3].target);
            damping = glide(damping, s->damping.target);
            open = glide(open, s->input.target);
            width = glide(width, s->width.target);
            mix = glide(mix, s->mix.target);
        }
        q31 in = (open == Q31_MAX ? p[i] : q31_mul_q31(p[i], open)) >> 1;
        low0 = lowpass(low0, line0[i], damping);
        low1 = lowpass(low1, line1[i], damping);
        low2 = lowpass(low2, line2[i], damping);
        low3 = lowpass(low3, line3[i], damping);
        q31 y0 = q31_mul_q31(low0, g0) >> 1, y1 = q31_mul_q31(low1, g1) >> 1;
        q31 y2 = q31_mul_q31(low2, g2) >> 1, y3 = q31_mul_q31(low3, g3) >> 1;
        q31 sum01 = y0 + y1, diff01 = y0 - y1, sum23 = y2 + y3, diff23 = y2 - y3;
        line0[i] = q31_add_sat(q31_add_sat(sum01, sum23), in);
        line1[i] = q31_sub_sat(q31_add_sat(diff01, diff23), in);
        line2[i] = q31_add_sat(q31_sub_sat(sum01, sum23), in);
        line3[i] = q31_sub_sat(q31_sub_sat(diff01, diff23), in);

        /* Mid and side: left (l0 + l1 + l2 - l3) / 4, right (l0 - l1 + l2 + l3) / 4 at full width. */
        q31 mid = (low0 >> 2) + (low2 >> 2), side = q31_mul_q31((low1 >> 2) - (low3 >> 2), width);
        out_l[i] = q31_crossfade(x_l, mid + side, mix);
        out_r[i] = q31_crossfade(x_r, mid - side, mix);
    }
    *t = (network_state){ { low0, low1, low2, low3 }, { g0, g1, g2, g3 }, damping, open, width, mix };
}

/*
 * A sub-block of n <= SUB frames, in passes over it, each a short loop that keeps its values in registers: the lines
 * read; the input into the pre-delay; the diffusers; the network and the output. Each control glides in the one pass
 * that uses it, so every frame sees the same values whatever the sub-blocks are.
 */
static void run(reverb_state *s, const q31 *in_l, const q31 *in_r, q31 *out_l, q31 *out_r, uint32_t n)
{
    int32_t *buffer = s->scratch;                    /* SPAN: a gliding line's burst */
    q31 *p = s->scratch + SPAN;                      /* SUB: the pre-delay's output, then the diffusers' */
    int32_t *write = s->scratch + SPAN + SUB;        /* GLIDING x SUB: the taps, then what goes in */
    int32_t *diffused = write + GLIDING * SUB;       /* DIFFUSERS x SUB */

    /* The lines read: the pre-delay into p, the network's lines into their write buffers (each frame's tap is read
     * before its input is written there). */
    read_line(s, 0, buffer, p, n);
    for (unsigned j = 1; j < GLIDING; j++) {
        read_line(s, j, buffer, write + j * SUB, n);
    }

    /* In: the mono sum, the low cut, into the pre-delay. */
    q31 cut = s->cut, low_cut = s->low_cut.value;
    const q31 low_cut_target = s->low_cut.target;
#pragma GCC unroll 1
    for (uint32_t i = 0; i < n; i++) {
        q31 m = (in_l[i] >> 1) + (in_r[i] >> 1);
        low_cut = glide(low_cut, low_cut_target);
        cut = lowpass(cut, m, low_cut);
        write[i] = q31_sub_sat(m, cut);
    }
    s->cut = cut;
    s->low_cut.value = low_cut;

    /* The diffusers: v = p + g r, out r - g v, r the diffuser's line. */
    for (unsigned k = 0; k < DIFFUSERS; k++) {
        int32_t *line = diffused + k * SUB;
        jim_ring_get(&s->diffuser[k], diffuser_length[k], line, n);
    #pragma GCC unroll 1
    for (uint32_t i = 0; i < n; i++) {
            q31 r = line[i];
            q31 v = q31_add_sat(p[i], diffuser_scale(r, k));
            line[i] = v;
            p[i] = q31_sub_sat(r, diffuser_scale(v, k));
        }
        jim_ring_put(&s->diffuser[k], line, n);
    }

    /* The network and the output; without the glides when all are settled (each glide then changes nothing). */
    network_state t = { { s->low[0], s->low[1], s->low[2], s->low[3] },
                        { s->gain[0].value, s->gain[1].value, s->gain[2].value, s->gain[3].value },
                        s->damping.value, s->input.value, s->width.value, s->mix.value };
    int settled = s->damping.value == s->damping.target && s->input.value == s->input.target &&
                  s->width.value == s->width.target && s->mix.value == s->mix.target;
    for (unsigned k = 0; k < 4u; k++) {
        settled &= s->gain[k].value == s->gain[k].target;
    }
    if (settled) {
        network(&t, s, p, write + SUB, in_l, in_r, out_l, out_r, n, 0);
    } else {
        network(&t, s, p, write + SUB, in_l, in_r, out_l, out_r, n, 1);
    }
    for (unsigned k = 0; k < 4u; k++) {
        s->low[k] = t.low[k];
        s->gain[k].value = t.gain[k];
    }
    s->damping.value = t.damping;
    s->input.value = t.open;
    s->width.value = t.width;
    s->mix.value = t.mix;
    for (unsigned j = 0; j < GLIDING; j++) {
        jim_ring_put(&s->gliding[j], write + j * SUB, n);
    }
}

static void process(void *state, const q31 *in_l, const q31 *in_r, q31 *out_l, q31 *out_r, uint32_t frames)
{
    reverb_state *s = state;
    if (s->gliding[0].data == NULL) { /* no bulk: the input as it comes */
    #pragma GCC unroll 1
    for (uint32_t i = 0; i < frames; i++) {
            out_l[i] = in_l != NULL ? in_l[i] : 0;
            out_r[i] = in_r != NULL ? in_r[i] : 0;
        }
        return;
    }
    for (uint32_t done = 0; done < frames; done += SUB) {
        uint32_t n = frames - done < SUB ? frames - done : SUB;
        run(s, in_l != NULL ? in_l + done : silence, in_r != NULL ? in_r + done : silence, out_l + done, out_r + done,
            n);
    }
}

const jim_module jim_engine_reverb = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_EFFECT,
    .id = "org.jimos.reverb",
    .name = "reverb",
    .flags = JIM_FLAG_TAIL,
    .state_size = sizeof(reverb_state),
    .state_align = _Alignof(reverb_state),
    .bulk_size = BULK_WORDS * sizeof(int32_t), /* 59 KB: the lines, and the scratch's room */
    /* the effects list (ABI 5): size on blue, decay on green, the mix on white (the owner: as the drive's) */
    .listed = { JIM_REVERB_PARAM_SIZE + 1u, JIM_REVERB_PARAM_DECAY + 1u, JIM_REVERB_PARAM_MIX + 1u },
    .params = {
        [JIM_REVERB_PARAM_SIZE] = { "size", 26000 },      /* x0.75 */
        [JIM_REVERB_PARAM_DECAY] = { "decay", 14000 },    /* 1.1 s */
        [JIM_REVERB_PARAM_TONE] = { "tone", 20000 },
        [JIM_REVERB_PARAM_MIX] = { "mix", 9000 },         /* 0.27 */
        [JIM_REVERB_PARAM_PREDELAY] = { "pre-delay", 3000 }, /* 10 ms */
        [JIM_REVERB_PARAM_WIDTH] = { "width", Q15_MAX },
        [JIM_REVERB_PARAM_LOW_CUT] = { "low cut", 6000 }, /* 36 Hz */
    },
    .taps = { [JIM_REVERB_TAP_FREEZE] = "freeze" },
    .help = { "a room to a hall: size, then decay", "freeze: holds the tail" },
    .init = init,
    .handle_event = handle_event,
    .process = process,
};
