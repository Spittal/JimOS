/*
 * Drive: the first effect module (M4.3).
 *
 * Simple on purpose: it is the example a new developer copies for an effect, and it proves one ABI serves a synth's
 * effect slot and the master rack. Per channel, per sample:
 *
 *   x      the input (silence if the slot has none)
 *   g      x * gain * 2/3, saturated to [-1, 1)
 *   s      soft clip: g + (g - g^3) / 2                  1.5g - 0.5g^3: slope 1.5 at 0, flat at +-1, odd
 *          so a quiet signal is gained by exactly `gain` (1x..64x), and the output reaches full scale (and stays
 *          there) once x * gain reaches 1.5
 *   d      DC blocker: a one-pole highpass at 6.9 Hz     odd as the clipper is, a lopsided wave (a pulse, a saw
 *                                                        mid-filter) clips more on one side: DC up to -29 dB
 *   w      tone: a one-pole lowpass on d                 about 1 kHz (tone 0) to no filtering (tone max)
 *   out    (x * (1 - mix) + w * mix) * level
 *
 * The clipper runs at the base rate, not oversampled: at high drive it aliases. That is the price of "simple"
 * (227 cycles a stereo frame, 2.5% of the audio budget: bench/bench_effect.c, a simulator estimate); an oversampled
 * shaper is a later module, not this one.
 *
 * Every parameter glides to its new value with a one-pole smoother per sample (time constant 128 samples, about
 * 3 ms), so turning an encoder doesn't click or zipper, and the output is the same whatever the host's block size.
 *
 * Fixed point (jim/dsp/fixed.h): signal and the smoothed parameters in Q31, every product q31_mul_q31 (three 16x16
 * multiplies on the Blackfin; q31_mul_q15 has no fast path and costs two 32-bit multiplies), but for the clipper's
 * cube. No 64-bit arithmetic, no floating point.
 */
#include "jim/engines/drive.h"

#include <stddef.h>

/* Gain: the signal times a Q15 factor, then shifted left by GAIN_SHIFT, saturating. The factor includes the 2/3 that
 * makes the clipper's slope 1.5 into unity: it runs from GAIN_UNITY (1x for a quiet signal) to GAIN_TOP (64x). */
#define GAIN_SHIFT 6
#define GAIN_UNITY 341 /* 2^15 / 2^6 * 2/3, rounded: 0.999x */
#define GAIN_TOP 21845 /* 64x that: 63.99x, +36 dB */
#define GAIN_HIGH (Q31_MAX >> GAIN_SHIFT) /* largest value whose shift fits */
#define GAIN_LOW (-GAIN_HIGH - 1)         /* shifts to exactly Q31_MIN */

/* Tone: the lowpass coefficient, from TONE_DARK (a = 0.13, a cutoff near 1 kHz at 44.1 kHz) to Q15_MAX (open). */
#define TONE_DARK 4260

#define SMOOTH_SHIFT 7 /* parameter glide: 1/128 of the way each sample */
#define DC_SHIFT 10    /* DC blocker pole 1 - 2^-10: a corner at 44100 / (2 pi 1024) = 6.9 Hz */

typedef struct smoothed {
    q31 value; /* a Q15 setting in Q31 (target: setting << 16), gliding */
    q31 target;
} smoothed;

typedef struct filters filters;

typedef struct drive_state {
    smoothed gain;  /* GAIN_UNITY..GAIN_TOP */
    smoothed tone;  /* TONE_DARK..Q15_MAX */
    smoothed mix;   /* 0..Q15_MAX */
    smoothed level; /* 0..Q15_MAX */
    struct filters {
        q31 dc_in, dc_out, lowpass; /* the DC blocker's last input and output, the tone's lowpass: half scale */
    } filters[2];                   /* left, right */
} drive_state;

/* A parameter's 0..1 value squared (or cubed): a gentle start, most of the range near the top. */
static q15 squared(q15 v)
{
    return q31_to_q15(q15_mul_q31(v, v));
}

static q15 gain_for(q15 v)
{
    q15 cubed = q31_to_q15(q15_mul_q31(squared(v), v));
    return (q15)(GAIN_UNITY + q31_to_q15(q15_mul_q31(cubed, (q15)(GAIN_TOP - GAIN_UNITY))));
}

static q15 tone_for(q15 v)
{
    return (q15)(TONE_DARK + q31_to_q15(q15_mul_q31(squared(v), (q15)(Q15_MAX - TONE_DARK))));
}

static void set_param(drive_state *s, uint8_t index, q15 value)
{
    value = value < 0 ? 0 : value;
    switch (index) {
    case JIM_DRIVE_PARAM_DRIVE: s->gain.target = q15_to_q31(gain_for(value)); break;
    case JIM_DRIVE_PARAM_TONE: s->tone.target = q15_to_q31(tone_for(value)); break;
    case JIM_DRIVE_PARAM_MIX: s->mix.target = q15_to_q31(value); break;
    case JIM_DRIVE_PARAM_LEVEL: s->level.target = q15_to_q31(value); break;
    default: break;
    }
}

static void init(void *state, const jim_module_config *config)
{
    (void)config;
    drive_state *s = state;
    for (uint8_t i = 0; i < JIM_ENCODERS; i++) {
        set_param(s, i, jim_engine_drive.params[i].initial);
    }
    /* Start at the initial values, not gliding up from zero. */
    s->gain.value = s->gain.target;
    s->tone.value = s->tone.target;
    s->mix.value = s->mix.target;
    s->level.value = s->level.target;
}

static void handle_event(void *state, const jim_event *event)
{
    if (event->type == JIM_EVENT_PARAM) {
        set_param(state, event->param, event->value);
    }
}

#define INLINE static inline __attribute__((always_inline))

/* One step of a glide. Both values are 0..2^31 - 1, so their difference fits. Arithmetic shift: it settles within
 * 128 LSB below the target (a rising glide) or on it (a falling one). */
INLINE q31 glide(q31 value, q31 target)
{
    return value + ((target - value) >> SMOOTH_SHIFT);
}

/* Gain, then the soft clipper. */
INLINE q31 shape(q31 x, q31 gain)
{
    q31 g = q31_mul_q31(x, gain);
    g = g > GAIN_HIGH ? GAIN_HIGH : g;
    g = g < GAIN_LOW ? GAIN_LOW : g;
    g = (q31)((uint32_t)g << GAIN_SHIFT);
    /* The cube in Q15 (one multiply instruction each on the Blackfin): it only shapes the distortion, and its
     * rounding (2^-16) is about -100 dB at the output. g - g^3 lies in [-0.385, 0.385] for g in [-1, 1]: no
     * overflow; the sum saturates only at the very top. */
    q15 g15 = q31_to_q15(g);
    q31 cube = q15_mul_q31(q31_to_q15(q15_mul_q31(g15, g15)), g15);
    return q31_add_sat(g, (g - cube) >> 1);
}

/*
 * The DC blocker, y = x - x' + y' (1 - 2^-10), on s/2; y can briefly pass 0.5 (a full-scale step), and saturates at
 * 1 only for steps the clipper can't make. Then the tone: the lowpass moves a fraction `tone` of the way to y, and
 * stays between its old value and y. Returns full scale, saturated.
 */
INLINE q31 filter(filters *f, q31 s, q31 tone)
{
    q31 x = s >> 1;
    q31 y = q31_add_sat(x - f->dc_in, f->dc_out - (f->dc_out >> DC_SHIFT));
    f->dc_in = x;
    f->dc_out = y;
    f->lowpass = q31_add_sat(f->lowpass, q31_mul_q31(q31_sub_sat(y, f->lowpass), tone));
    return q31_add_sat(f->lowpass, f->lowpass);
}

/* dry + mix (wet - dry), then the level. The difference is taken at half scale and added back twice, saturating. */
INLINE q31 mix_level(q31 dry, q31 wet, q31 mix, q31 level)
{
    q31 half = q31_mul_q31((wet >> 1) - (dry >> 1), mix);
    return q31_mul_q31(q31_add_sat(q31_add_sat(dry, half), half), level);
}

/* The four settings, gliding. */
typedef struct settings {
    q31 gain, tone, mix, level;
} settings;

INLINE settings glide_all(settings now, const drive_state *s)
{
    return (settings){ glide(now.gain, s->gain.target), glide(now.tone, s->tone.target),
                       glide(now.mix, s->mix.target), glide(now.level, s->level.target) };
}

/*
 * One channel through the block. Each channel replays the same glides from the same start, so both see identical
 * settings with half the values live at once (one pass for both channels spilled the Blackfin's eight data
 * registers on most lines). Returns where the glides ended.
 */
static settings channel(const drive_state *s, filters *state, const q31 *in, q31 *out, uint32_t frames)
{
    settings now = { s->gain.value, s->tone.value, s->mix.value, s->level.value };
    filters f = *state;
    for (uint32_t n = 0; n < frames; n++) {
        q31 x = in != NULL ? in[n] : 0; /* read before out[n] is written: in place is allowed (ADR 0007) */
        now = glide_all(now, s);
        out[n] = mix_level(x, filter(&f, shape(x, now.gain), now.tone), now.mix, now.level);
    }
    *state = f;
    return now;
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *out_left, q31 *out_right,
                    uint32_t frames)
{
    drive_state *s = state;
    channel(s, &s->filters[0], in_left, out_left, frames);
    settings end = channel(s, &s->filters[1], in_right, out_right, frames);
    s->gain.value = end.gain;
    s->tone.value = end.tone;
    s->mix.value = end.mix;
    s->level.value = end.level;
}

const jim_module jim_engine_drive = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .listed = { JIM_DRIVE_PARAM_MIX + 1u, 0 }, /* the effects list's white encoder: its mix (ABI 4) */
    .kind = JIM_MODULE_EFFECT,
    .id = "org.jimos.drive",
    .name = "drive",
    .state_size = sizeof(drive_state),
    .state_align = _Alignof(drive_state),
    .params = {
        [JIM_DRIVE_PARAM_DRIVE] = { "drive", 13000 },  /* about 5x (+14 dB) */
        [JIM_DRIVE_PARAM_TONE] = { "tone", 26000 },
        [JIM_DRIVE_PARAM_MIX] = { "mix", Q15_MAX },
        [JIM_DRIVE_PARAM_LEVEL] = { "level", 9000 }, /* -11 dB: the chords come out about as loud as they went in */
    },
    .help = {
        "blue: drive (input gain)",
        "green: tone (dark to open)",
        "white: mix (dry to wet)",
        "orange: output level",
    },
    .init = init,
    .handle_event = handle_event,
    .process = process,
};
