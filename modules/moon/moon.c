/*
 * Moon: a tape echo. A loop of tape passes a record head and then three playback heads, at a third, two thirds and
 * all of the time; the heads' sum is fed back to the record head. Per frame (x the input as mono, (left + right) / 2):
 *
 *   T      the time: the control's (50 ms x 20^v), gliding as the delay's does (1/2048 of the way a frame, at most half
 *          a frame a frame): turning it bends the echoes' pitch, as the tape's speed would
 *   wow    T (1 + w), w = wow x 1% x (0.65 sin 0.5 Hz + 0.35 sin 0.83 Hz): the tape's slow speed drift, as delay, so
 *          its pitch wobble grows with the time as a real loop's does; flutter, wow x 5 frames x sin 7.1 Hz, added
 *          to every head as it is (the capstan's, whatever the time)
 *   h_k    head k read at k T / 3 (plus the flutter), interpolated between the two words around it, times its gain
 *          (gliding to 0 or to 1, 0.72 or 0.58 for one, two or three heads playing, so the sum stays about as loud)
 *   e      the heads' sum (saturating)
 *   fb     e without its lows (a one-pole highpass near 55 Hz, so nothing builds up under the loop) times feedback
 *          (0 to 1.15) and 1, 0.69 or 0.57 for one, two or three heads (so heads in step loop back as one would)
 *   tape   the record head writes clip(drive (lowpass(x + fb))) / drive: the tone's one-pole lowpass (dark to open)
 *          dulls each pass a little more, as tape does; then the drive (1x to 3x) into q31_soft_clip, 2/3 its input so
 *          unity when quiet, and back down by the drive (quiet echoes as loud at any drive, loud ones squashed
 *          harder): past a loop gain of 1 the echoes grow until the clip holds them, a steady, bounded song
 *   out    x + mix (wet - x) per side; wet is e with head 2 turned down on the left and head 1 on the right by
 *          `spread` (heads 1 and 2 apart, head 3 in the middle)
 *
 * Memory: the tape is a ring of Q31 words in bulk (SDRAM on the unit), 1 s and the wobble's room: 178 KB. Each
 * 16-frame sub-block reads, for each head playing, the run of words its frames need in one burst (jim/dsp/ring.h) into
 * fast memory (the host's audio scratch, or the end of bulk), and writes its 16 words in another. The shortest head
 * is 735 frames back, so a sub-block never reads what it writes. Less bulk: a shorter longest time; none: the input
 * passes through.
 *
 * The other controls glide a step every 16 frames (1/8 of the way: about the drive's 1/128 a frame), counted from the
 * first frame, not from where a host's block begins, so the output is the same whatever the block size; those heard
 * directly (the mix, the heads' gains) and the wow move in a straight line between the steps. The wow's sines are
 * worked out once a sub-block. Fixed point (jim/dsp/fixed.h): Q31 signal, no 64-bit arithmetic, no floats.
 *
 * The picture: a full moon rising from the bottom edge, and an astronaut for each head playing, running over its
 * horizon, a lap in 1.2 s plus four times the head's echo; it runs while its echoes sound (their level, followed over
 * about 0.2 s), stands, dimmed, when they don't, and fades in or out with its head. Behind it, faint copies, fewer
 * and fainter as the feedback falls: the echoes of its echoes.
 */
#include "jim/engines/moon.h"

#include <stddef.h>

#include "jim/dsp/osc_sine.h"
#include "jim/dsp/ring.h"
#include "jim/gfx.h"
#include "jim/iso.h"
#include "jim/path.h"
#include "jim/ui.h"

#define HEADS 3u
#define SUB 16u
#define SPAN_MAX 32u                       /* words a head's sub-block reads: at most 16 + 16 x 0.56 + 2 */
#define SCRATCH_WORDS (2u * SUB + HEADS * SPAN_MAX + 4u * SUB) /* places, flutter, reads, writes, heads: 768 B */
#define FRAC_BITS 12
#define TIME_MIN_FRAMES 2205u              /* 50 ms */
#define TIME_MAX_FRAMES 44100u             /* 1 s */
#define MARGIN 460u                        /* beyond the longest time: 1% wow, the flutter, the interpolation */
#define LOG2_TIME_MIN_Q12 1514312          /* log2(2205 x 4096), Q16 */
#define TIME_PER_STEP 17703                /* log2(20) / 16, Q16 */
#define GLIDE_SHIFT 11
#define GLIDE_MOST 2048
#define SMOOTH_SHIFT 7
#define WOW_A 48696u                       /* 0.5 Hz as a phase increment */
#define WOW_B 80835u                       /* 0.83 Hz */
#define FLUTTER 691480u                    /* 7.1 Hz */
#define WOW_DEPTH 21474836                 /* 1% in Q31 */
#define WOW_A_SHARE 1395864371             /* 0.65 */
#define WOW_B_SHARE 751619277              /* 0.35 */
#define FLUTTER_Q12 20480                  /* 5 frames */
#define THIRD 715827883
#define TWO_THIRDS 1431655765
#define FEEDBACK_TOP_HALF 1234803098       /* 1.15 / 2 */
#define DRIVE_LOW 357913941                /* 1x: (2/3) / 4, the clip's 2/3 and the quadrupling after */
#define DRIVE_SPAN 715827883               /* to 3x */
#define TONE_DARK 5150                     /* the lowpass's coefficient at tone 0: about 1.2 kHz */
#define HIGHPASS_SHIFT 7                   /* the loop's highpass: about 55 Hz */
#define LEVEL_ATTACK 3                     /* the picture's level: up an eighth of the way a sub-block */
#define LEVEL_RELEASE 9                    /* down 1/512 a sub-block: about 0.2 s */
#define LAP_FRAMES 52920u                  /* an astronaut's lap: 1.2 s, plus four times its head's echo */

static const q31 silence[SUB];
static const char *const heads_choices[] = { "1", "2", "3", "1+2", "2+3", "1+3", "1+2+3", NULL };
static const uint8_t heads_mask[7] = { 1u, 2u, 4u, 3u, 6u, 5u, 7u };
static const q31 heads_gain[4] = { 0, Q31_MAX, 1546188227 /* 0.72 */, 1245540516 /* 0.58 */ };
/* The feedback times 1 / (n x the gain): n heads in step loop back no louder than one, so the loop sings past the
 * same setting whichever play. */
static const q31 heads_loop[4] = { 0, Q31_MAX, 1491347389 /* 0.694 */, 1234197060 /* 0.575 */ };
static const q31 head_ratio[HEADS] = { THIRD, TWO_THIRDS, Q31_MAX };

typedef struct glider {
    q31 value, target;
} glider;

/* A control heard directly (the mix, a head's gain): at each sub-block's start it aims a glide's step further (`end`)
 * and moves there in equal steps a frame. */
typedef struct ramp {
    q31 value, target, end, step;
} ramp;

typedef struct moon_state {
    jim_ring tape;          /* null data: no bulk, the input passes through */
    int32_t *scratch;       /* SCRATCH_WORDS of fast memory */
    uint32_t t;             /* frames since the start: where each sub-block begins */
    uint32_t time;          /* the last head's delay now, frames Q12, gliding */
    uint32_t time_target;
    uint32_t time_longest;
    glider feedback, tone, wow, drive, spread;
    glider makeup;          /* 1 / the drive's gain: quiet echoes as loud at any drive */
    ramp mix;
    ramp gain[HEADS];       /* each head's */
    q31 wobble, wobble_end, wobble_step;  /* the wow: a share of the time, Q31 */
    q31 flutter, flutter_end, flutter_step; /* frames Q12 */
    q31 rest;               /* the loop's highpass: its lowpass */
    q31 low;                /* the record path's lowpass */
    jim_phase wow_a, wow_b, flutter_phase;
    uint8_t heads;          /* the choice */
    q31 feedback_set;       /* what the control asks (halved), before heads_loop */
    /* the picture's: written by process, read by visual */
    q31 level[HEADS];       /* each head's echo level, followed */
    q31 peak[HEADS];        /* each head's loudest this sub-block */
    uint32_t run[HEADS];    /* where each astronaut is on its lap (a turn: 2^32) */
    uint32_t pace[HEADS];   /* how far a frame, running flat out */
} moon_state;

/* ---- exp2 (as the delay's) ---- */

static const uint32_t exp2_table[33] = {
    1073741824, 1097253708, 1121280436, 1145833280, 1170923762, 1196563654, 1222764986, 1249540052, 1276901417,
    1304861917, 1333434672, 1362633090, 1392470869, 1422962010, 1454120821, 1485961921, 1518500250, 1551751076,
    1585730000, 1620452965, 1655936265, 1692196547, 1729250827, 1767116489, 1805811301, 1845353420, 1885761398,
    1927054196, 1969251188, 2012372174, 2056437387, 2101467502, 2147483648u,
};

static uint32_t exp2_u32(int32_t x)
{
    x = x < 0 ? 0 : x > (31 << 16) - 1 ? (31 << 16) - 1 : x;
    uint32_t f = (uint32_t)x & 0xFFFFu, i = f >> 11, r = f & 2047u;
    uint32_t v = exp2_table[i] + ((((exp2_table[i + 1u] - exp2_table[i]) >> 5) * r) >> 6);
    uint32_t octave = (uint32_t)x >> 16;
    return octave >= 30u ? v << (octave - 30u) : v >> (30u - octave);
}

/* ---- the controls ---- */

static uint32_t choice(q15 v, uint32_t n)
{
    return ((uint32_t)v * (n - 1u) + 16384u) >> 15;
}

static q15 squared(q15 v)
{
    return q31_to_q15(q15_mul_q31(v, v));
}

/* Each astronaut's pace: a lap in 1.2 s plus four times its head's echo. A division a change of time (a turn, or an
 * LFO's period), never a frame. */
static void pace(moon_state *s)
{
    for (uint32_t k = 0; k < HEADS; k++) {
        uint32_t echo = (uint32_t)q31_mul_q31((q31)(s->time_target >> FRAC_BITS), head_ratio[k]);
        s->pace[k] = 0xFFFFFFFFu / (LAP_FRAMES + 4u * echo);
    }
}

static void heads(moon_state *s)
{
    uint32_t mask = heads_mask[s->heads];
    uint32_t count = (mask & 1u) + ((mask >> 1) & 1u) + ((mask >> 2) & 1u);
    for (uint32_t k = 0; k < HEADS; k++) {
        s->gain[k].target = (mask >> k) & 1u ? heads_gain[count] : 0;
    }
    s->feedback.target = q31_mul_q31(s->feedback_set, heads_loop[count]);
}

static void set_param(moon_state *s, uint8_t index, q15 v)
{
    v = v < 0 ? 0 : v;
    switch (index) {
    case JIM_MOON_PARAM_TIME: {
        uint32_t t = exp2_u32(LOG2_TIME_MIN_Q12 + ((v * TIME_PER_STEP) >> 11));
        t = t < (TIME_MIN_FRAMES << FRAC_BITS) ? TIME_MIN_FRAMES << FRAC_BITS : t;
        t = t < s->time_longest ? t : s->time_longest;
        s->time_target = (t + (1u << (FRAC_BITS - 1))) & ~((1u << FRAC_BITS) - 1u);
        pace(s);
        break;
    }
    case JIM_MOON_PARAM_FEEDBACK:
        s->feedback_set = q15_mul_q31(v, (q15)(FEEDBACK_TOP_HALF >> 16));
        heads(s);
        break;
    case JIM_MOON_PARAM_HEADS:
        s->heads = (uint8_t)choice(v, 7u);
        heads(s);
        break;
    case JIM_MOON_PARAM_MIX: s->mix.target = q15_to_q31(v); break;
    case JIM_MOON_PARAM_WOW: s->wow.target = q15_to_q31(v); break;
    case JIM_MOON_PARAM_TONE:
        s->tone.target = q15_to_q31((q15)(TONE_DARK + q31_to_q15(q15_mul_q31(squared(v), Q15_MAX - TONE_DARK))));
        break;
    case JIM_MOON_PARAM_DRIVE: { /* the gain 1 + more / DRIVE_LOW, 1x to 3x; the makeup its inverse (a division) */
        const q31 more = q31_mul_q31(q15_to_q31(squared(v)), DRIVE_SPAN);
        s->drive.target = DRIVE_LOW + more;
        s->makeup.target = q15_to_q31((q15)((uint32_t)(DRIVE_LOW >> 16) * (uint32_t)Q15_MAX /
                                            (uint32_t)((DRIVE_LOW + more) >> 16)));
        break;
    }
    case JIM_MOON_PARAM_SPREAD: s->spread.target = q15_to_q31(v); break;
    default: break;
    }
}

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    moon_state *s = state;
    uint32_t words = config->bulk != NULL ? config->bulk_bytes / sizeof(int32_t) : 0u;
    words = words < jim_engine_moon.bulk_size / sizeof(int32_t) ? words : jim_engine_moon.bulk_size / sizeof(int32_t);
    int32_t *bulk = config->bulk;
    if (config->audio_scratch != NULL && config->audio_scratch_bytes >= SCRATCH_WORDS * sizeof(int32_t)) {
        s->scratch = config->audio_scratch;
    } else if (words >= SCRATCH_WORDS) {
        words -= SCRATCH_WORDS; /* no fast scratch: the end of bulk instead (slower, the same bits) */
        s->scratch = bulk + words;
    }
    s->time_longest = TIME_MIN_FRAMES << FRAC_BITS;
    if (s->scratch != NULL && words >= TIME_MIN_FRAMES + MARGIN + 1u) {
        jim_ring_init(&s->tape, bulk, words);
        uint32_t longest = words - MARGIN;
        longest = longest < TIME_MAX_FRAMES ? longest : TIME_MAX_FRAMES;
        s->time_longest = longest << FRAC_BITS;
    }
    for (uint8_t i = 0; i < JIM_PARAM_COUNT; i++) {
        set_param(s, i, jim_engine_moon.params[i].initial);
    }
    s->time = s->time_target;
    s->feedback.value = s->feedback.target;
    s->tone.value = s->tone.target;
    s->mix.value = s->mix.end = s->mix.target;
    s->wow.value = s->wow.target;
    s->drive.value = s->drive.target;
    s->makeup.value = s->makeup.target;
    s->spread.value = s->spread.target;
    for (uint32_t k = 0; k < HEADS; k++) {
        s->gain[k].value = s->gain[k].end = s->gain[k].target;
        s->run[k] = k * 0x55555555u; /* a third of a lap apart */
    }
}

static void handle_event(void *state, const jim_event *event)
{
    if (event->type == JIM_EVENT_PARAM) {
        set_param(state, event->param, event->value);
    }
}

/* ---- the sound ---- */

JIM_INLINE uint32_t glide_time(uint32_t time, uint32_t target)
{
    int32_t diff = (int32_t)(target - time);
    int32_t step = diff >> GLIDE_SHIFT;
    step = step > GLIDE_MOST ? GLIDE_MOST : step < -GLIDE_MOST ? -GLIDE_MOST : step;
    step = (step == 0 || step == -1) ? diff : step;
    return time + (uint32_t)step;
}

/* y += (x - y) a */
JIM_INLINE q31 lowpass(q31 y, q31 x, q31 a)
{
    return q31_add_sat(y, q31_mul_q31(q31_sub_sat(x, y), a));
}

/* Head k's place at frame i: k T / 3 and the flutter, frames Q12. */
JIM_INLINE uint32_t place(const int32_t *time, const int32_t *flutter, uint32_t k, uint32_t i)
{
    return (uint32_t)(q31_mul_q31(time[i], head_ratio[k]) + flutter[i]);
}

/* A head's sample at frame i of the sub-block, from its burst (read from `first` frames back). */
JIM_INLINE q31 head_at(const int32_t *read, uint32_t first, uint32_t at, uint32_t i)
{
    uint32_t older = first - (at >> FRAC_BITS) + i;
    q31 fraction = (q31)((at & ((1u << FRAC_BITS) - 1u)) << (31 - FRAC_BITS));
    return q31_crossfade(read[older + 1u], read[older], fraction);
}

JIM_INLINE q31 magnitude(q31 x)
{
    return x < 0 ? (x == Q31_MIN ? Q31_MAX : -x) : x;
}

/* One step of a glide at the sub-block's rate: 1/8 of the way each 16 frames (about 1/128 a frame), landing exactly. */
JIM_INLINE q31 glide16(q31 value, q31 target)
{
    q31 d = target - value, step = d >> 3;
    return value + ((step == 0 || step == -1) ? d : step);
}

JIM_INLINE void aim(ramp *r)
{
    r->value = r->end; /* exactly where the last sub-block aimed */
    r->end = glide16(r->value, r->target);
    r->step = (r->end - r->value) >> 4;
}

/* The wow (a share of the time) and the flutter (frames Q12) where the tape will be at phases a, b and f. */
static void wobble_at(const moon_state *s, jim_phase a, jim_phase b, jim_phase f, q31 *wobble, q31 *flutter)
{
    const q31 wow = s->wow.value;
    if (wow == 0) {
        *wobble = *flutter = 0;
        return;
    }
    q31 drift = q31_add_sat(q31_mul_q31(jim_sine_at(a), WOW_A_SHARE), q31_mul_q31(jim_sine_at(b), WOW_B_SHARE));
    *wobble = q31_mul_q31(q31_mul_q31(drift, wow), WOW_DEPTH);
    *flutter = q31_mul_q31(q31_mul_q31(jim_sine_at(f), wow), FLUTTER_Q12);
}

/*
 * At each sub-block's start (every 16 frames from the first, wherever a host's block begins, so the output doesn't
 * depend on the block size): the slower controls take a glide's step, the mix and the heads' gains aim one further,
 * the wow and the flutter aim where they will be in 16 frames. Inside, they move in a straight line.
 */
static void plan(moon_state *s)
{
    s->feedback.value = glide16(s->feedback.value, s->feedback.target);
    s->tone.value = glide16(s->tone.value, s->tone.target);
    s->drive.value = glide16(s->drive.value, s->drive.target);
    s->makeup.value = glide16(s->makeup.value, s->makeup.target);
    s->spread.value = glide16(s->spread.value, s->spread.target);
    s->wow.value = glide16(s->wow.value, s->wow.target);
    aim(&s->mix);
    for (uint32_t k = 0; k < HEADS; k++) {
        aim(&s->gain[k]);
    }
    s->wow_a += WOW_A * SUB;
    s->wow_b += WOW_B * SUB;
    s->flutter_phase += FLUTTER * SUB;
    s->wobble = s->wobble_end;
    s->flutter = s->flutter_end;
    wobble_at(s, s->wow_a, s->wow_b, s->flutter_phase, &s->wobble_end, &s->flutter_end);
    s->wobble_step = (s->wobble_end - s->wobble) >> 4;
    s->flutter_step = (s->flutter_end - s->flutter) >> 4;
}

/* n frames (at most SUB), not crossing a multiple of SUB in t. */
static void run(moon_state *s, const q31 *in_l, const q31 *in_r, q31 *out_l, q31 *out_r, uint32_t n)
{
    if ((s->t & (SUB - 1u)) == 0u) {
        plan(s);
    }
    int32_t *time = s->scratch;          /* SUB: the last head's place at each frame */
    int32_t *flutter = time + SUB;       /* SUB */
    int32_t *read = flutter + SUB;       /* HEADS x SPAN_MAX: the bursts */
    int32_t *write = read + HEADS * SPAN_MAX; /* SUB: to the tape */
    q31 *sum = write + SUB;              /* SUB: the heads' sum */
    q31 *head0 = sum + SUB, *head1 = head0 + SUB; /* SUB each: heads 1 and 2 alone, for the spread */

    /* Where the tape is at each frame: the time's glide, the wow, the flutter. */
    uint32_t t = s->time;
    q31 wobble = s->wobble, fl = s->flutter;
    const q31 wobble_step = s->wobble_step, flutter_step = s->flutter_step;
    const uint32_t target = s->time_target;
#pragma GCC unroll 1
    for (uint32_t i = 0; i < n; i++) {
        t = glide_time(t, target);
        time[i] = (int32_t)t + q31_mul_q31((q31)t, wobble);
        flutter[i] = fl;
        wobble += wobble_step;
        fl += flutter_step;
    }
    s->time = t;
    s->wobble = wobble;
    s->flutter = fl;

    /* Each head playing (or fading): one burst of the words its frames need, then its frames, alone (all three at
     * once spill the Blackfin's registers). */
#pragma GCC unroll 1
    for (uint32_t i = 0; i < n; i++) {
        sum[i] = head0[i] = head1[i] = 0;
    }
    for (uint32_t k = 0; k < HEADS; k++) {
        ramp *r = &s->gain[k];
        if (r->value == 0 && r->end == 0) {
            s->peak[k] = 0;
            continue;
        }
        const uint32_t first = place(time, flutter, k, 0) >> FRAC_BITS;
        const uint32_t last = place(time, flutter, k, n - 1u) >> FRAC_BITS;
        uint32_t span = n + first - last + 1u;
        span = span < SPAN_MAX ? span : SPAN_MAX; /* never: the tape moves at most 0.56 of a frame a frame */
        int32_t *from = read + k * SPAN_MAX;
        jim_ring_get(&s->tape, first + 1u, from, span);
        q31 *alone = k == 0u ? head0 : k == 1u ? head1 : NULL;
        q31 g = r->value, peak = 0;
        const q31 step = r->step, ratio = head_ratio[k];
#pragma GCC unroll 1
        for (uint32_t i = 0; i < n; i++) {
            const uint32_t at = (uint32_t)(q31_mul_q31(time[i], ratio) + flutter[i]);
            g += step;
            const q31 h = q31_mul_q31(head_at(from, first, at, i), g);
            const q31 m = magnitude(h);
            peak = m > peak ? m : peak;
            sum[i] = q31_add_sat(sum[i], h);
            if (alone != NULL) {
                alone[i] = h;
            }
        }
        r->value = g;
        s->peak[k] = peak;
    }

    /* The loop, the record head, the output. */
    const q31 feedback = s->feedback.value, tone = s->tone.value, drive = s->drive.value, makeup = s->makeup.value;
    const q31 spread = s->spread.value, mix_step = s->mix.step;
    q31 mix = s->mix.value, rest = s->rest, low = s->low;
#pragma GCC unroll 1
    for (uint32_t i = 0; i < n; i++) {
        const q31 x_l = in_l[i], x_r = in_r[i]; /* read before out[i] is written: in place is allowed (ADR 0007) */
        const q31 e = sum[i];
        rest += q31_sub_sat(e, rest) >> HIGHPASS_SHIFT; /* the lows, taken out of the loop */
        q31 fb = q31_mul_q31(q31_sub_sat(e, rest), feedback);
        fb = q31_add_sat(fb, fb); /* the feedback is stored halved */
        low = lowpass(low, q31_add_sat((x_l >> 1) + (x_r >> 1), fb), tone);
        q31 g = q31_mul_q31(low, drive);
        g = q31_add_sat(g, g);
        g = q31_add_sat(g, g);
        write[i] = q31_mul_q31(q31_soft_clip(g), makeup);
        mix += mix_step;
        out_l[i] = q31_crossfade(x_l, q31_sub_sat(e, q31_mul_q31(head1[i], spread)), mix);
        out_r[i] = q31_crossfade(x_r, q31_sub_sat(e, q31_mul_q31(head0[i], spread)), mix);
    }
    jim_ring_put(&s->tape, write, n);
    s->mix.value = mix;
    s->rest = rest;
    s->low = low;
    s->t += n;

    /* The picture's: each head's level, followed; each astronaut on, as fast as its echoes are loud. */
    for (uint32_t k = 0; k < HEADS; k++) {
        q31 l = s->level[k];
        const q31 p = s->peak[k];
        l += (p - l) >> (p > l ? LEVEL_ATTACK : LEVEL_RELEASE);
        s->level[k] = l;
        const q31 activity = l > (Q31_MAX >> 5) ? Q31_MAX : l << 5; /* full from -30 dB */
        s->run[k] += (uint32_t)q31_mul_q31((q31)(s->pace[k] * n), activity);
    }
}

static void process(void *state, const q31 *in_l, const q31 *in_r, q31 *out_l, q31 *out_r, uint32_t frames)
{
    moon_state *s = state;
    if (s->tape.data == NULL) { /* no bulk: the input as it comes */
        for (uint32_t i = 0; i < frames; i++) {
            out_l[i] = in_l != NULL ? in_l[i] : 0;
            out_r[i] = in_r != NULL ? in_r[i] : 0;
        }
        return;
    }
    for (uint32_t done = 0; done < frames;) {
        uint32_t n = SUB - (s->t & (SUB - 1u));
        n = frames - done < n ? frames - done : n;
        run(s, in_l != NULL ? in_l + done : silence, in_r != NULL ? in_r + done : silence, out_l + done, out_r + done,
            n);
        done += n;
    }
}

/* ---- the page ---- */

#define WHITE JIM_RGB(0xee, 0xee, 0xee)
#define MOON JIM_RGB(0x9a, 0x9a, 0x9a)        /* white, faded: the moon is the stage, not a control */
#define GREEN_FADED JIM_RGB(0x13, 0x88, 0x5c) /* feedback's green at 0.6: the echoes' echoes */
#define STAR JIM_RGB(0x59, 0x59, 0x59)

static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    const moon_state *s = state;
    char n[12];
    if (param == JIM_MOON_PARAM_TIME) {
        uint32_t ms = ((s->time_target >> FRAC_BITS) * 10u + 220u) / 441u;
        if (ms >= 1000u) {
            jim_decimal(text, (int32_t)(ms / 1000u));
            jim_str_append(text, (int)max, ".");
            jim_decimal(n, (int32_t)(ms % 1000u / 100u));
            jim_str_append(text, (int)max, n);
            jim_str_append(text, (int)max, "s");
        } else {
            jim_decimal(text, (int32_t)ms);
            jim_str_append(text, (int)max, "ms");
        }
        return (int)((ms - 50u) * 1000u / 950u);
    }
    if (param == JIM_MOON_PARAM_FEEDBACK) {
        int32_t pc = (int32_t)(((uint32_t)s->feedback_set + 5368709u) / 10737418u); /* twice the halved, in % */
        jim_decimal(text, pc);
        jim_str_append(text, (int)max, "%");
        return pc * 1000 / 115;
    }
    return -2;
}

/* Where an astronaut stands: a point on the screen (JIM_SUB units), a radius out from it (none here) and the cos and
 * sin of the way up (straight up the screen: things stand upright seen from above at an angle). */
typedef struct frame_on {
    int cx, cy, r;
    q31 c, sn;
    int flip; /* 1, or -1: running the other way */
} frame_on;

/* A point u along the horizon (the way the astronaut runs) and v up from it, JIM_SUB units, to the screen. */
static JIM_COLD void at_point(const frame_on *f, int u, int v, int *x, int *y)
{
    const int d = f->r + v;
    *x = f->cx + (q31_mul_q31(f->c, d << 4) >> 4) - (q31_mul_q31(f->sn, (u * f->flip) << 4) >> 4);
    *y = f->cy + (q31_mul_q31(f->sn, d << 4) >> 4) + (q31_mul_q31(f->c, u << 4) >> 4);
}

static JIM_COLD void line_on(jim_path *p, const frame_on *f, int u0, int v0, int u1, int v1)
{
    int x, y;
    at_point(f, u0, v0, &x, &y);
    jim_move(p, x, y);
    at_point(f, u1, v1, &x, &y);
    jim_line_to(p, x, y);
}

/* q31 v times n, n a few thousand. */
static JIM_COLD int times(q31 v, int n)
{
    return q31_mul_q31(v, n << 4) >> 4;
}

/* An astronaut running over the horizon, about 15 px tall: a round helmet, a pack on its back (a bar), a body, arms and
 * legs (bent at the knee) swinging with its stride, the distance it has run, so its feet never slide. One path, one
 * stroke. */
static JIM_COLD void astronaut(const jim_canvas *c, const frame_on *f, uint32_t stride, jim_rgb565 colour, int alpha)
{
    const int S = JIM_SUB;
    const q31 swing = jim_sine_at(stride);
    const q31 lift = jim_sine_at(stride + 0x40000000u);
    const int reach = times(swing, 3 * S);                       /* the feet: +-3 px */
    const int arm = times(swing, 3 * S);                         /* the hands, against the feet */
    const int up_a = lift > 0 ? times(lift, 2 * S) : 0;          /* a foot off the ground */
    const int up_b = lift < 0 ? times(-lift, 2 * S) : 0;
    const int bob = times(swing < 0 ? -swing : swing, S / 2);    /* up a little mid-stride */
    const int hip = 5 * S + bob, neck = 9 * S + bob, head = 12 * S + bob;
    static int16_t words[96];
    jim_path p;
    jim_path_begin(&p, words, (int)(sizeof words / sizeof words[0]));
    int x, y;
    for (int leg = 0; leg < 2; leg++) { /* hip, knee (forward of the line between), foot */
        const int foot = leg ? reach : -reach, up = leg ? up_a : up_b;
        at_point(f, 0, hip, &x, &y);
        jim_move(&p, x, y);
        at_point(f, foot / 2 + S, (hip + up) / 2, &x, &y);
        jim_line_to(&p, x, y);
        at_point(f, foot, up, &x, &y);
        jim_line_to(&p, x, y);
    }
    line_on(&p, f, 0, hip, S, neck);                          /* the body, leaning into the run */
    line_on(&p, f, S, neck - S, arm + S, neck - 4 * S);       /* the arms */
    line_on(&p, f, S, neck - S, -arm + S, neck - 4 * S);
    line_on(&p, f, -2 * S, hip + 3 * S / 2, -S, neck);        /* the pack: a bar behind the body */
    at_point(f, 3 * S / 2, head, &x, &y);                     /* the helmet */
    jim_circle(&p, x, y, 5 * S / 2);
    jim_style style = JIM_STYLE(colour);
    style.width = 22;
    style.cap = JIM_CAP_ROUND;
    style.join = JIM_JOIN_ROUND;
    style.alpha = alpha;
    jim_stroke(c, &p, &style);
}

/* A circle lying flat on the moon (jim/iso.h), `n` pieces, added to the pen's path. */
static JIM_COLD void flat_ring(jim_iso *iso, int cx, int cy, int r, int n)
{
    for (int k = 0; k < n; k++) {
        const uint32_t a = (uint32_t)k * (0xFFFFFFFFu / (uint32_t)n);
        const jim_iso_pt at = jim_iso_at(iso, cx + times(jim_sine_at(a + 0x40000000u), r), cy + times(jim_sine_at(a), r), 0);
        if (k == 0) {
            jim_iso_move(iso, at);
        } else {
            jim_iso_line(iso, at);
        }
    }
    jim_close(&iso->path);
}

/* The picture: a block of the moon seen from above at an angle (isometric, as Bricks and the stack page: jim/iso.h,
 * docs/drawing.md), craters and a flag on it, and an astronaut for each head playing, running laps round it while
 * its echoes sound (standing, dimmed, when they don't), faint green copies behind it for the echoes' echoes. */
static JIM_COLD void visual(const void *state, const struct jim_canvas *canvas, int x0, int y0, int x1, int y1)
{
    const moon_state *s = state;
    const jim_canvas *c = canvas;
    const int S = JIM_SUB;
    const int h = y1 - y0;
    const int side = (h - 21) * S; /* the block's side: room above for the astronauts, below for its depth */
    static int16_t words[256];
    jim_iso iso = { .c = c, .words = words, .max = (int)(sizeof words / sizeof words[0]),
                    .ox = (x0 + x1) / 2 * S, .oy = (y0 + 15) * S };
    const int mid = side / 2;

    /* A few stars, fixed (in 1/256 of the picture's width and height), none behind the moon. */
    static const uint8_t stars[12][2] = {
        { 14, 40 }, { 40, 150 }, { 62, 70 }, { 88, 200 }, { 104, 24 }, { 150, 12 },
        { 176, 110 }, { 196, 30 }, { 214, 170 }, { 232, 60 }, { 246, 130 }, { 120, 90 },
    };
    for (int i = 0; i < 12; i++) {
        const int x = x0 + stars[i][0] * (x1 - x0) / 256, y = y0 + stars[i][1] * h / 256;
        const int dx = x * S - iso.ox, dy = y * S - (iso.oy + mid);
        if ((dx < 0 ? -dx : dx) / 2 + (dy < 0 ? -dy : dy) > mid + 16 * S) {
            jim_fill(c, x, y, x + 1, y + 1, STAR);
        }
    }

    /* The moon: a block, lit from the left, and a few craters on it. */
    const jim_iso_box block = { 0, 0, -5 * S, side, side, 5 * S };
    jim_iso_draw_box(&iso, &block, MOON, 52, 26, 256);
    static const int8_t craters[4][3] = { { 15, 22, 7 }, { 44, 13, 5 }, { 50, 46, 7 }, { 21, 52, 4 } }; /* 1/64 of it */
    jim_iso_begin(&iso);
    for (int i = 0; i < 4; i++) {
        flat_ring(&iso, craters[i][0] * side / 64, craters[i][1] * side / 64, craters[i][2] * side / 64, 12);
    }
    jim_iso_stroke(&iso, 18, MOON, 130);

    /* An astronaut a head, the echoes' echoes behind each; those on the far half of the lap, the flag, the rest. */
    const int echoes = (int)(s->feedback_set >> 28); /* 0..4: a copy for each quarter of 0.575 */
    const int track = mid - 5 * S;
    char note[16];
    int shown = 0;
    for (int near = 0; near < 2; near++) {
        for (uint32_t k = 0; k < HEADS; k++) {
            const q31 g = s->gain[k].value > s->gain[k].target ? s->gain[k].value : s->gain[k].target;
            const int there = (int)(((uint32_t)g >> 23) * 256u / ((uint32_t)Q31_MAX >> 23)); /* 0..256, with its head */
            if (there < 8) {
                continue;
            }
            shown += near;
            const q31 level = s->level[k];
            const int activity = level > (Q31_MAX >> 5) ? 256 : (int)((uint32_t)level >> 18); /* full from -30 dB */
            const int lit = there * (128 + activity / 2) / 256;
            for (int j = echoes; j >= 0; j--) {
                const uint32_t lap = s->run[k] - (uint32_t)j * 0x0E38E38Eu; /* 20 degrees apart */
                const uint32_t angle = lap + k * 0x55555555u;               /* each head starts a third round */
                const q31 cs = jim_sine_at(angle + 0x40000000u), sn = jim_sine_at(angle);
                if (((cs >> 1) + (sn >> 1) > 0) != near) {
                    continue;
                }
                int alpha = lit;
                for (int e = 0; e < j; e++) {
                    alpha = alpha * 5 / 9;
                }
                if (j > 0) {
                    alpha = alpha * activity / 256;
                }
                if (alpha < 6) {
                    continue;
                }
                const jim_iso_pt feet = jim_iso_at(&iso, mid + times(cs, track), mid + times(sn, track), 0);
                const frame_on f = { feet.x, feet.y, 0, 0, -Q31_MAX, (cs >> 1) + (sn >> 1) < 0 ? 1 : -1 };
                astronaut(c, &f, lap * 4u, j ? GREEN_FADED : WHITE, alpha);
            }
        }
        if (!near) { /* the flag, in the middle */
            const jim_iso_pt foot = jim_iso_at(&iso, mid, mid, 0);
            jim_iso_begin(&iso);
            jim_move(&iso.path, foot.x, foot.y);
            jim_line_to(&iso.path, foot.x, foot.y - 12 * S);
            jim_line_to(&iso.path, foot.x + 7 * S, foot.y - 10 * S);
            jim_line_to(&iso.path, foot.x, foot.y - 8 * S);
            jim_iso_stroke(&iso, 18, MOON, 256);
        }
    }
    jim_decimal(note, shown);
    jim_ui_note("moon.astronauts", note, x0, y0, x1 - x0, h);
}

static JIM_COLD int animating(const void *state)
{
    const moon_state *s = state;
    for (uint32_t k = 0; k < HEADS; k++) {
        if (s->level[k] > (Q31_MAX >> 12) || s->gain[k].value != s->gain[k].target) {
            return 1;
        }
    }
    return 0;
}

const jim_module jim_engine_moon = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_EFFECT,
    .id = "org.jimos.moon",
    .name = "moon",
    .state_size = sizeof(moon_state),
    .state_align = _Alignof(moon_state),
    .bulk_size = (TIME_MAX_FRAMES + MARGIN + SCRATCH_WORDS) * sizeof(int32_t), /* 179 KB: 1 s, and the scratch's room */
    /* the effects list: time on blue, feedback on green, the mix on white */
    .listed = { JIM_MOON_PARAM_TIME + 1u, JIM_MOON_PARAM_FEEDBACK + 1u, JIM_MOON_PARAM_MIX + 1u },
    .params = {
        [JIM_MOON_PARAM_TIME] = { "time", 21800 },        /* about 370 ms */
        [JIM_MOON_PARAM_FEEDBACK] = { "feedback", 13000 }, /* 0.46 */
        [JIM_MOON_PARAM_HEADS] = { "heads", 21845 },      /* 2+3 */
        [JIM_MOON_PARAM_MIX] = { "mix", 12000 },
        [JIM_MOON_PARAM_WOW] = { "wow", 9000 },
        [JIM_MOON_PARAM_TONE] = { "tone", 16000 },
        [JIM_MOON_PARAM_DRIVE] = { "drive", 8000 },
        [JIM_MOON_PARAM_SPREAD] = { "spread", 16384 },
    },
    .choices = { [JIM_MOON_PARAM_HEADS] = heads_choices },
    .help = { "a loop of tape, three heads along it", "turning time bends the pitch, like tape",
              "feedback past 0.9 sings on by itself" },
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .animating = animating,
    .visual = visual,
    .show = show,
};
