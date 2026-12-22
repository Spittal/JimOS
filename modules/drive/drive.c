/*
 * Drive: a soft clipper with a tone, a mix and a level. It is the example a new developer copies for an effect. Per
 * channel:
 *
 *   two    the input at twice the rate                   jim/dsp/twice.h: what the clipper makes above 22 kHz doesn't
 *                                                        come back down as wrong notes
 *   g      two * gain * 2/3, saturated to [-1, 1)
 *   s      soft clip: g + (g - g^3) / 2                  1.5g - 0.5g^3: slope 1.5 at 0, flat at +-1, odd
 *          so a quiet signal is gained by exactly `gain` (1x..64x), and the output reaches full scale (and stays
 *          there) once two * gain reaches 1.5; then back to the plain rate
 *   d      DC blocker: a one-pole highpass at 6.9 Hz     odd as the clipper is, a lopsided wave (a pulse, a saw
 *                                                        mid-filter) clips more on one side: DC up to -29 dB
 *   w      tone: a one-pole lowpass on d                 about 1 kHz (tone 0) to no filtering (tone max)
 *   out    (x * (1 - mix) + w * mix) * level             x as late as w is (jim_twice_dry), so a half mix is clean too
 *
 * Every parameter glides to its new value with a one-pole smoother per sample (time constant 128 samples, about
 * 3 ms), so turning an encoder doesn't click or zipper, and the output is the same whatever the host's block size.
 *
 * Fixed point (jim/dsp/fixed.h): signal and the smoothed parameters in Q31, every product q31_mul_q31 but for the
 * clipper's cube. The clipper is q31_soft_clip and the mix q31_crossfade.
 */
#include "jim/engines/drive.h"
#include "jim/dsp/smooth.h"
#include "jim/dsp/twice.h"

#include <stddef.h>

/* Gain: the signal times a Q15 factor, then shifted left by GAIN_SHIFT, saturating. The factor includes the 2/3 that
 * makes the clipper's slope 1.5 into unity: it runs from GAIN_UNITY (1x for a quiet signal) to GAIN_TOP (64x). */
#define GAIN_SHIFT 6
#define GAIN_UNITY 341 /* 2^15 / 2^6 * 2/3, rounded: 0.999x */
#define GAIN_TOP 21845 /* 64x that: 63.99x, +36 dB */
#define TWICE_SHIFT 2 /* the signal is a quarter of full scale at twice the rate */
#define GAIN_HIGH (Q31_MAX >> (GAIN_SHIFT + TWICE_SHIFT)) /* largest value whose shift fits */
#define GAIN_LOW (-GAIN_HIGH - 1)                         /* shifts to exactly Q31_MIN */

/* Tone: the lowpass coefficient, from TONE_DARK (a = 0.13, a cutoff near 1 kHz at 44.1 kHz) to Q15_MAX (open). */
#define TONE_DARK 4260

#define SMOOTH_SHIFT 7 /* parameter glide: 1/128 of the way each sample */
#define SUB 32u        /* frames a pass */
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
        jim_twice twice;
        jim_dc dc;
        q31 lowpass; /* the tone's: both at half scale */
    } filters[2];    /* left, right */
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

static JIM_COLD void init(void *state, const jim_module_config *config)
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

/* Gain, then the soft clipper: a quarter of full scale in and out. */
JIM_INLINE q31 shape(q31 x, q31 gain)
{
    q31 g = q31_mul_q31(x, gain);
    g = g > GAIN_HIGH ? GAIN_HIGH : g;
    g = g < GAIN_LOW ? GAIN_LOW : g;
    return q31_soft_clip((q31)((uint32_t)g << (GAIN_SHIFT + TWICE_SHIFT))) >> TWICE_SHIFT;
}

/* The four settings, gliding. */
typedef struct settings {
    q31 gain, tone, mix, level;
} settings;

/*
 * n <= SUB frames of one channel, `now` the settings before them; returns them after. Each channel replays the same
 * glides from the same start, so both see identical settings. in and out may be the same (ADR 0007).
 */
static settings channel(const drive_state *s, filters *f, settings now, const q31 *in, q31 *out, uint32_t n)
{
    q31 two[2 * SUB], dry[SUB], wet[SUB];
    jim_twice_up(&f->twice, in, two, n);
    jim_twice_dry(&f->twice, two, dry, n);
    for (uint32_t i = 0; i < n; i++) {
        now.gain = jim_glide(now.gain, s->gain.target, SMOOTH_SHIFT);
        two[2 * i] = shape(two[2 * i], now.gain);
        two[2 * i + 1] = shape(two[2 * i + 1], now.gain);
    }
    jim_twice_down(&f->twice, two, wet, n);
    jim_dc_block(&f->dc, wet, n, DC_SHIFT);
    q31 lowpass = f->lowpass;
    for (uint32_t i = 0; i < n; i++) { /* at half scale until the level: a clipped wave overshoots its clip */
        now.tone = jim_glide(now.tone, s->tone.target, SMOOTH_SHIFT);
        now.mix = jim_glide(now.mix, s->mix.target, SMOOTH_SHIFT);
        now.level = jim_glide(now.level, s->level.target, SMOOTH_SHIFT);
        lowpass = jim_lowpass(lowpass, wet[i], now.tone);
        const q31 half = q31_mul_q31(q31_crossfade(dry[i], lowpass, now.mix), now.level);
        out[i] = q31_add_sat(half, half);
    }
    f->lowpass = lowpass;
    return now;
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *out_left, q31 *out_right,
                    uint32_t frames)
{
    static const q31 silence[SUB]; /* the slot has no input */
    drive_state *s = state;
    for (uint32_t at = 0; at < frames; at += SUB) {
        const uint32_t n = frames - at < SUB ? frames - at : SUB;
        const settings now = { s->gain.value, s->tone.value, s->mix.value, s->level.value };
        channel(s, &s->filters[0], now, in_left ? in_left + at : silence, out_left + at, n);
        const settings end = channel(s, &s->filters[1], now, in_right ? in_right + at : silence, out_right + at, n);
        s->gain.value = end.gain;
        s->tone.value = end.tone;
        s->mix.value = end.mix;
        s->level.value = end.level;
    }
}

const jim_module jim_engine_drive = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .listed = { 0, 0, JIM_DRIVE_PARAM_MIX + 1u }, /* the effects list: its mix, on white (ABI 4) */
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
    .help = { "a soft clipper, then the tone" }, /* notes only: the host shows the controls (ui-kit.md) */
    .init = init,
    .handle_event = handle_event,
    .process = process,
};
