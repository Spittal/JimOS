/*
 * Gears: a subtractive synth with a backlash distortion (E154; docs/further-reading/plans/engine-series.md). It replaces Sub, the
 * M1 reference voice, whose voice it grew from.
 *
 * Per voice:
 *   - two oscillators of one shape, morphing sine, triangle, saw, square, narrow pulse, all band-limited (polyBLEP
 *     saws, a polyBLAMP triangle, the sine table); the second detuned, and faded in with the detune (at none it isn't computed);
 *   - a sub oscillator, a square an octave below the first;
 *   - the voice's level (the shared voice's amp envelope and velocity), applied here, before the grind, so the
 *     grind hears the note die away;
 *   - grind (the owner, 2026-12-12: a tube amp's saturation that opens the filter, and breaks down near the top):
 *     drive into a biased soft clip and a second clip (asymmetric: a tube's even harmonics), then backlash (below),
 *     whose slack opens only past half grind (the sound chokes and sputters); the note's level times the grind opens
 *     the cutoff, and past half the cutoff shakes; before the filter;
 *   - a trapezoidal state-variable low-pass with half keyboard tracking;
 *   - every note in the centre of the stereo field (the owner, 2026-12-07; unison places its own).
 * Eight voices; the shared voice (jim/dsp/voice.h; the expression service) plays them: the amp envelope, play mode, glide,
 * unison and bend are the host's voice bank (T2), the same on every engine.
 *
 * Backlash is the slack between two gears' teeth: when the driving gear turns back, the driven one doesn't move
 * until the slack is taken up. Here the output follows the input only once the input is more than the gap away from
 * it, and is then dragged along a gap behind:
 *     y = x - gap  when x > y + gap,   y = x + gap  when x < y - gap,   y unchanged otherwise.
 * then a gentle high-pass takes out the offset that leaves (on a saw the output trails the long rise). A clipper
 * flattens a wave's peaks; backlash eats its turns. Loud, it lags the wave and adds odd harmonics; quiet,
 * the signal hardly leaves the slack and the sound chops and sputters. So it changes as a note dies away, not a
 * fixed fuzz.
 *
 * Parameters: shape, cutoff, detune, grind; with shift: sub, resonance. No filter envelope (the owner, 2026-12-12:
 * the modulators move the cutoff).
 *
 * Control rate. Envelopes, filter coefficients, gains and the grind's settings are computed once per TICK frames on
 * an absolute grid the engine tracks itself, and gains are interpolated linearly per sample. Because the grid is
 * absolute, output does not depend on how the host splits blocks (the block-size test proves it). Events act at
 * their exact frame: a note-on starts its oscillators there and ramps its gain to the next tick, a pitch change
 * (mono, legato) lands there; note-offs and parameter changes take effect at the next tick (at most 0.7 ms later).
 * The cutoff, the detune, the sub and the grind glide there over a few ticks, so a turn never clicks (2026-12-12).
 */
#include "jim/engines/gears.h"

#include <stdbool.h>
#include <stddef.h>

#include "jim/dsp/osc_blep.h"
#include "jim/dsp/osc_sine.h"
#include "jim/dsp/svf.h"
#include "jim/dsp/voice.h"
#include "jim/gfx.h"
#include "jim/ui.h"
#include "screen.h"

#define VOICES JIM_VOICES
#define TICK JIM_VOICE_TICK
#define TICK_SHIFT 5
#define VOICE_GAIN ((q15)11469) /* 0.35 a voice */
#define NOT_TURNED 0xFFu
#define TURNING_TIME (JIM_SAMPLE_RATE * 4u / 5u) /* a turned part's name stays 0.8 s, in audio frames: time, not drawn
                                                * frames (docs/drawing.md, speed 7) */

/* The encoders (the owner, 2026-12-07, as the mockup): blue the shape, green the cutoff, white the detune, orange the
 * grind; with shift, blue the sub, green the resonance; white and orange none (the filter envelope and grind's place
 * went, 2026-12-12). */
enum { PARAM_SHAPE, PARAM_CUTOFF, PARAM_DETUNE, PARAM_GRIND, PARAM_SUB, PARAM_RESONANCE };

/* The cutoff's range, 1/256 semitone: notes 64 (330 Hz; the owner, 2026-12-12: about 300 Hz above the old 33 Hz floor)
 * to 124 (10.5 kHz). */
#define CUTOFF_LOW (64 << 8)
#define CUTOFF_SPAN ((124 - 64) << 8)
#define DETUNE_PER_STEP 573  /* 30 cents at Q15_MAX: 2^(30/1200) - 1 in Q15 */
#define SNAP 900             /* 2.7% of a span, Q15 (300 of the dial's 32767): a shape the bars show at a whole
                                      * wave's percent (33 is 10650-10977, the saw 10923) plays that wave, on its own
                                      * cheaper path; a 2.7% blend is not heard */
#define HALF_CYCLE 0x80000000u
#define NARROWEST 0x1999999au /* the narrowest pulse: a tenth of a cycle */
/* The second oscillator's level reaches full at an eighth of the detune's range (about 4 cents). */
#define OSC2_RAMP 8

/* Backlash leaves an offset: on a saw the output trails a gap below the input through the long rise and a gap above
 * it only for the drop, and a held gear stays wherever the slack left it. A one-pole high-pass after the grind
 * removes it: y = x - x1 + y1 - y1 / 2^8, its corner at about 27 Hz. */
#define DC_SHIFT 8
/* A voice stops only once the high-pass has settled too (below about -60 dB), so a held offset can't click off. */
#define DC_SETTLED (1 << 21)

/* The grind's memory: the slack (where the driven gear sits) and the high-pass's last input and output. */
typedef struct grind_state {
    q31 slack, x1, y1;
} grind_state;

/* The shape's four spans, each morphing from one wave to the next (the triangle: the owner, 2026-12-12). */
enum { SPAN_SINE_TRI, SPAN_TRI_SAW, SPAN_SAW_SQUARE, SPAN_SQUARE_PULSE };

typedef struct voice {
    /* Audio rate, read every sample. */
    jim_phase phase1, phase2, phase_sub;
    uint32_t increment1, increment2, increment_sub;
    jim_blep_norm norm1, norm2, norm_sub;
    uint32_t normed1, normed2, normed_sub; /* the increments the norms were made for */
    jim_svf filter;
    jim_svf_coefs coefs;
    grind_state grind;
    q31 level, level_step, level_target; /* the amp envelope times the velocity, Q31, ramped per sample */
    q31 gain_l, gain_r;                  /* the place in the stereo field times VOICE_GAIN: set each tick, not ramped
                                          * (the level's ramp fades every note in; only unison moves a voice) */
    /* Control rate. */
    bool active;      /* rendering: the shared voice sounds, or its level ramp hasn't landed */
} voice;

typedef struct gears_state {
    voice voices[VOICES];
    jim_voices shared;  /* the amp envelope, play mode and pitch of each voice (voice i is shared.voice[i]) */
    jim_expression_reader style; /* the channel's expression, the core's (T2): read, E283 */
    uint32_t tick_pos;  /* frames since the last tick, 0..TICK-1 */
    /* The shape: which span, how far along it (Q15), and the second saw's offset in the pulse span. */
    uint32_t span;
    q15 morph;
    uint32_t width;
    q15 osc2_level;     /* the second oscillator, faded in with the detune */
    q15 sub_level;
    /* What the encoders last set: the cutoff, the second oscillator's and the sub's levels and the grind glide there a
     * tick at a time (control_tick), so turning one doesn't step the sound (the owner, 2026-12-12: zipper). */
    int32_t cutoff_to;
    q15 osc2_to, sub_to, grind_to;
    int32_t cutoff;     /* base cutoff pitch, 1/256 semitone */
    q31 damping;
    int32_t detune;     /* Q15 fraction of 30 cents' ratio */
    /* Grind: off at 0. Its value; the drive (a Q15 sixteenth of the gain, 1..16); the bias before the first clip
     * (Q31); the backlash's gap (Q31, none below half); the output's gain (Q15), so turning grind up distorts
     * without getting much louder; the cutoff it opens at full level (1/256 semitone) and how far it shakes it. */
    bool grind;
    q15 grind_v;
    q15 drive;
    q31 bias;
    q31 rest;           /* the two clips' output at silence (the bias's): taken off, so silence stays 0 */
    q31 gap;
    q15 out;
    int32_t grind_open, grind_shake;
    uint32_t noise;     /* the shake's random walk (an LCG, a tick at a time) */
    /* The screen (screen.c): written here and in idle(), read by draw(). */
    q15 resonance;          /* as set (the damping doesn't map back to it) */
    uint16_t frame;         /* frames drawn: the sparks' flicker, the art's pace */
    uint8_t turning;        /* GEARS_PART_* of the parameter last set: its name shows (E177: nothing dims) */
    uint32_t turning_left;  /* audio frames until they don't */
    uint8_t shown;          /* the part whose name the last frame drew: one frame more redraws it away */
    uint8_t turned;         /* that parameter: its name on screen, if it has one (NOT_TURNED: a load) */
    bool fresh;             /* a parameter was set since the last frame (idle() clears it) */
    int32_t spin;           /* the driver's turn (1/65536 turn): process() turns it with the sound (E178) */
    int32_t drawn_spin;     /* E201: spin as the last frame drew it (idle() sets it): unmoved, the picture is still */
    gears_camera camera;    /* where the art looks, eased toward gears_picture_aim a frame at a time (zoom 0: not yet
                             * aimed, the first frame looks straight there) */
    q15 heard;              /* the output's level, smoothed (E178): the sparks fly while it sounds */
    int32_t pitch;          /* the sounding voices' pitch in Hz, weighted by their levels, smoothed */
    int32_t heard_x, pitch_x; /* the two, smoothed, with 8 bits more */
    jim_voices_expression expression; /* E326: the notes' own bend, pressure and timbre (per-note expression) */
} gears_state;

/* Grind's settings from its value v, 0..Q15_MAX: the gain 1 + 15 v^2 into the clips (gentle at first), a bias
 * up to a fifth of full scale (the tube's lean), the slack only past half (to 0.55 at the top: the breakdown), the
 * output 0.444 / (1 + 3v) with the slack's make-up, the cutoff opened up to 36 semitones, shaken up to 14 past half. */
static void set_grind(gears_state *s, int32_t v)
{
    s->grind = v > 0;
    s->grind_v = (q15)v;
    const int32_t square = (v * v) >> 15;                         /* v^2, Q15 */
    const int32_t gain = 32768 + square * 15;                     /* 1 + 15 v^2, Q15 (1..16): gentle at first */
    s->drive = (q15)((gain >> 4) > Q15_MAX ? Q15_MAX : gain >> 4); /* a sixteenth */
    s->bias = (q31)((uint32_t)((v * 6554) >> 15) << 16);          /* v / 5 of full scale */
    const q31 first = q31_soft_clip(s->bias);
    s->rest = q31_soft_clip(q31_add_sat(first, q31_mul_q15(first, (q15)v))); /* grind_step's clips at silence */
    const int32_t past = v > 16384 ? (v - 16384) * 2 : 0;         /* 0..1 over the top half, Q15 */
    const int32_t slack = (((past * past) >> 15) * 18022) >> 15;  /* past^2 * 0.55, Q15 */
    s->gap = (q31)((uint32_t)slack << 16);
    const int32_t back = (14550 << 15) / (32768 + 3 * v);         /* 0.444 / (1 + 3v), Q15: the clips' own gain (1.5
                                                                     * each) out, then about as loud as clean */
    const int32_t out = (back << 15) / (32768 - slack);           /* with the slack made up */
    s->out = (q15)(out > Q15_MAX ? Q15_MAX : out);
    s->grind_open = (v * (36 << 8)) >> 15;
    s->grind_shake = (((past * past) >> 15) * (14 << 8)) >> 15;
}

static void set_param(gears_state *s, uint8_t index, q15 value)
{
    int32_t v = value < 0 ? 0 : value;
    switch (index) {
    case PARAM_SHAPE: {
        const int32_t along = v * 4; /* 0..4 spans, Q15 */
        s->span = (uint32_t)(along >> 15);
        if (s->span > SPAN_SQUARE_PULSE) {
            s->span = SPAN_SQUARE_PULSE;
        }
        s->morph = (q15)(along - ((int32_t)s->span << 15));
        if (along >= 4 * 32768 - 4) {
            s->morph = Q15_MAX;
        }
        /* Near a whole wave, the whole wave: a pure sine or saw has a path of its own (one waveform an oscillator,
         * not two crossfaded), and the presets sit on them. */
        if (s->morph < SNAP) {
            s->morph = 0;
        } else if (s->morph > Q15_MAX - SNAP && s->span < SPAN_SQUARE_PULSE) {
            s->span++;
            s->morph = 0;
        }
        /* The pulse span narrows the square's half cycle to a tenth. */
        s->width = HALF_CYCLE - ((HALF_CYCLE - NARROWEST) >> 15) * (uint32_t)s->morph; /* 32-bit: no __muldi3 */
        break;
    }
    case PARAM_CUTOFF: s->cutoff_to = CUTOFF_LOW + ((v * CUTOFF_SPAN) >> 15); break;
    case PARAM_DETUNE:
        s->detune = (v * DETUNE_PER_STEP) >> 15;
        s->osc2_to = (q15)(v * OSC2_RAMP > Q15_MAX ? Q15_MAX : v * OSC2_RAMP);
        break;
    case PARAM_GRIND: s->grind_to = (q15)v; break;
    case PARAM_SUB: s->sub_to = (q15)v; break;
    case PARAM_RESONANCE:
        s->damping = jim_svf_damping((q15)v);
        s->resonance = (q15)v;
        break;
    default: break;
    }
}

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    gears_state *s = state;
    for (uint8_t i = 0; i < JIM_PARAM_COUNT; i++) {
        set_param(s, i, jim_engine_gears.params[i].initial);
    }
    s->cutoff = s->cutoff_to; /* where they start: no glide */
    s->osc2_level = s->osc2_to;
    s->sub_level = s->sub_to;
    set_grind(s, s->grind_to);
    jim_voices_init(&s->shared);
    jim_voices_expressive(&s->shared, &s->expression); /* E326 */
    jim_expression_open(&s->style, config ? config->expression : 0);
}

/* A polyBLEP norm kept within 1/64 of its increment: while glide or bend move the pitch every tick, it is remade only
 * when the increment has moved more than that since (a 32-bit division, about 190 cycles; bench_voice). The
 * correction's shape is then off by at most 1.6 %, against a correction that is itself a few percent of the step. */
static void renorm(uint32_t increment, uint32_t *normed, jim_blep_norm *norm)
{
    const uint32_t moved = increment > *normed ? increment - *normed : *normed - increment;
    if (moved > *normed >> 6) {
        *norm = jim_blep_norm_for(increment);
        *normed = increment;
    }
}

/* The oscillators' increments from the shared voice's pitch now (glide, bend and unison in it). */
static void tune(const gears_state *s, voice *v, jim_voice *shared)
{
    v->increment1 = shared->increment;
    v->increment2 = v->increment1 + (v->increment1 >> 15) * (uint32_t)s->detune;
    v->increment_sub = v->increment1 >> 1;
    renorm(v->increment1, &v->normed1, &v->norm1);
    renorm(v->increment2, &v->normed2, &v->norm2);
    renorm(v->increment_sub, &v->normed_sub, &v->norm_sub);
    shared->moved = 0;
}

/* `timbre`: the notes' timbre (E326) is heard: a constant where it is called, so the steady path (no note expressed)
 * has no test of it a voice, only control_tick's one a tick. */
static inline __attribute__((always_inline)) void voice_control_as(gears_state *s, voice *v, uint32_t frames,
                                                                   int timbre)
{
    const unsigned slot = (unsigned)(v - s->voices);
    jim_voice *shared = &s->shared.voice[slot];
    q31 amp = jim_voice_tick(&s->shared, slot);
    if (shared->moved || v->increment2 != v->increment1 + (v->increment1 >> 15) * (uint32_t)s->detune) {
        tune(s, v, shared); /* a new pitch, or a new detune */
    }

    int32_t pitch = s->cutoff
                    + ((int32_t)shared->note - 60) * 128; /* half keyboard tracking */
    if (s->grind) { /* the grind opens the filter as loud as the note is, and past half shakes it */
        pitch += (s->grind_open * (v->level >> 16)) >> 15; /* at most 9216 x 32767: 32 bits */
        if (s->grind_shake) {
            s->noise = s->noise * 1664525u + 1013904223u;
            pitch += (s->grind_shake * ((int32_t)(s->noise >> 16) - 32768)) >> 15; /* 3584 x 32768 at most */
        }
    }
    if (timbre) { /* E326: a note's timbre (MPE's controller 74) opens its */
        pitch += ((int32_t)s->expression.note[slot].timbre - 64) * 96; /* filter, 24 semitones either way */
    }
    v->coefs = jim_svf_design(pitch, s->damping);

    v->level_target = q31_mul_q15(amp, shared->velocity);
    /* every note in the centre (the owner, 2026-12-07), unison's voices in their spread (jim_voice's pan: 0 but
     * unison) */
    const jim_phase phase = (uint32_t)(shared->pan + 32768) << 14;
    const q15 pan_l = jim_sine_q15_at(phase + 0x40000000u), pan_r = jim_sine_q15_at(phase);
    v->gain_l = q31_mul_q15((q31)pan_l << 16, VOICE_GAIN);
    v->gain_r = q31_mul_q15((q31)pan_r << 16, VOICE_GAIN);
    if (frames == TICK) {
        v->level_step = (v->level_target - v->level) >> TICK_SHIFT;
    } else {
        v->level_step = (v->level_target - v->level) / (int32_t)frames;
    }
}

/* The two kinds of control tick, each out of line as voice_control was (E326: inlined into the tick, the compiler
 * laid the steady path out differently, a thousand cycles a block apart). */
static __attribute__((noinline)) void voice_control(gears_state *s, voice *v, uint32_t frames)
{
    voice_control_as(s, v, frames, 0);
}
static __attribute__((noinline)) void voice_control_timbre(gears_state *s, voice *v, uint32_t frames)
{
    voice_control_as(s, v, frames, 1);
}

/* At each tick boundary: snap ramps to their targets, then plan the next tick. */
static inline __attribute__((always_inline)) void control_voices(gears_state *s, int timbre)
{
    for (size_t i = 0; i < VOICES; i++) {
        voice *v = &s->voices[i];
        if (!v->active) {
            continue;
        }
        v->level = v->level_target;
        if (!s->shared.voice[i].active && v->level == 0 && v->grind.y1 < DC_SETTLED && v->grind.y1 > -DC_SETTLED) {
            v->active = false; /* released to silence, and the ramp has landed */
            continue;
        }
        if (timbre) {
            voice_control_timbre(s, v, TICK);
        } else {
            voice_control(s, v, TICK);
        }
    }
}

static void follow(gears_state *s, uint32_t mask);

/* A tick's glide toward a value an encoder set: an eighth of the way (about 6 ms to settle), the last steps whole. */
static int32_t toward(int32_t at, int32_t to)
{
    const int32_t d = to - at;
    return d / 8 ? at + d / 8 : to;
}

static void control_tick(gears_state *s)
{
    s->cutoff = toward(s->cutoff, s->cutoff_to);
    s->osc2_level = (q15)toward(s->osc2_level, s->osc2_to);
    s->sub_level = (q15)toward(s->sub_level, s->sub_to);
    if (s->grind_v != s->grind_to || s->grind != (s->grind_to > 0)) {
        set_grind(s, toward(s->grind_v, s->grind_to));
    }
    const uint32_t started = jim_voices_tick(&s->shared);
    if (__builtin_expect(started != 0u, 0)) {
        follow(s, started); /* E349: a stolen voice's note, started after its fade */
    }
    if (__builtin_expect(s->shared.expressed != 0, 0)) { /* a note has its own expression: its timbre heard */
        control_voices(s, 1);
    } else {
        control_voices(s, 0);
    }
}

/* A new note on voice `slot` (the shared voice chose it): its oscillators and filter start afresh, from phases that
 * depend only on the slot, so the result doesn't depend on history. */
static void start(gears_state *s, unsigned slot)
{
    voice *v = &s->voices[slot];
    v->normed1 = v->normed2 = v->normed_sub = 0; /* norms made afresh */
    tune(s, v, &s->shared.voice[slot]);
    v->phase1 = 0;
    v->phase2 = slot << 28;
    v->phase_sub = 0;
    v->filter = (jim_svf){ 0, 0 };
    v->grind = (grind_state){ 0, 0, 0 };
    v->level = 0;
    v->active = true;
}

/* What the shared voice did at an event, applied to the voices it names (`mask`). */
static void follow(gears_state *s, uint32_t mask)
{
    for (unsigned i = 0; mask; i++, mask >>= 1) {
        if (!(mask & 1u)) {
            continue;
        }
        voice *v = &s->voices[i];
        const uint32_t news = jim_voice_take(&s->shared, i);
        if (news & JIM_VOICE_STARTED) {
            start(s, i);
        }
        if (news & JIM_VOICE_STARTED) {
            voice_control_timbre(s, v, TICK - s->tick_pos); /* ramp in from here to the next tick */
        }
    }
    /* A new pitch at the event's frame (mono, legato, unison), not a tick later. */
    for (unsigned i = 0; i < VOICES; i++) {
        if (s->voices[i].active && s->shared.voice[i].moved) {
            tune(s, &s->voices[i], &s->shared.voice[i]);
        }
    }
}

/* The channel's expression (T2), as the core has it now (the expression service, jim/module.h): taken
 * when its serial moved. A call of its own, so handle_event() carries only the check. */
static __attribute__((noinline)) void restyle(gears_state *s)
{
    follow(s, JIM_EXPRESSION_FOLLOW(&s->shared, s->style.state));
}

static void handle_event(void *state, const jim_event *event)
{
    gears_state *s = state;
    if (jim_expression_changed(&s->style)) {
        restyle(s);
    }
    switch (event->type) {
    case JIM_EVENT_NOTE_ON:
        follow(s, jim_voices_note_on_id(&s->shared, event->note, event->velocity, JIM_NOTE_ID(event)));
        break;
    case JIM_EVENT_NOTE_OFF:
        follow(s, jim_voices_note_off_id(&s->shared, event->note, JIM_NOTE_ID(event)));
        break;
    case JIM_EVENT_PARAM:
        set_param(s, event->param, event->value);
        if (s->fresh && s->turned != event->param) {
            /* Another parameter in the same frame: a sound or preset loading, not a hand. No name shows (one frame
             * still runs, so idle() sees this frame end). */
            s->turned = NOT_TURNED;
            s->turning = GEARS_PART_NONE;
            s->turning_left = 0;
        } else if (s->turned != NOT_TURNED || !s->fresh) {
            s->turned = event->param;
            s->turning = (uint8_t)(GEARS_PART_BLUE + (event->param & 3u)); /* shift's four: the encoders' colours */
            s->turning_left = TURNING_TIME;
        }
        s->fresh = true;
        break;
    case JIM_EVENT_EXPRESSION: /* a note's own bend and pressure (E314, E326): the shared voices play both */
        jim_voices_express(&s->shared, event->velocity, event->note, event->param, event->value);
        follow(s, 0);
        break;
    case JIM_EVENT_BEND:
        jim_voices_bend(&s->shared, event->value);
        break;
    case JIM_EVENT_STOP:
        follow(s, jim_voices_stop(&s->shared));
        break;
    default:
        break;
    }
}

/*
 * One oscillator's sample, +-0.5, for the shape's span (the same for a whole tick, so the loops below branch once,
 * outside): sine to saw, saw to square (the saw less a saw half a cycle on), square to a narrow pulse (two saws,
 * the second's offset narrowing). Each span ends where the next begins, so the morph has no step.
 */
JIM_INLINE q31 osc_sine_tri(jim_phase p, uint32_t inc, jim_blep_norm n, q15 morph)
{
    const q31 sine = jim_sine_at(p) >> 1, tri = jim_blamp_tri(p, inc, n) >> 1;
    return q31_add_sat(sine, q31_mul_q15(tri - sine, morph));
}

JIM_INLINE q31 osc_tri_saw(jim_phase p, uint32_t inc, jim_blep_norm n, q15 morph)
{
    const q31 tri = jim_blamp_tri(p, inc, n) >> 1, saw = jim_blep_saw(p, inc, n) >> 1;
    return q31_add_sat(tri, q31_mul_q15(saw - tri, morph));
}

JIM_INLINE q31 osc_saw_square(jim_phase p, uint32_t inc, jim_blep_norm n, q15 morph)
{
    return (jim_blep_saw(p, inc, n) >> 1) - q31_mul_q15(jim_blep_saw(p + HALF_CYCLE, inc, n) >> 1, morph);
}

JIM_INLINE q31 osc_pulse(jim_phase p, uint32_t inc, jim_blep_norm n, uint32_t width)
{
    return (jim_blep_saw(p, inc, n) >> 1) - (jim_blep_saw(p + width, inc, n) >> 1);
}

/* One sample of grind: the drive (16 x a sixteenth, saturating), the bias, a soft clip, a second soft clip at twice
 * 1 + v (the power stage), the gear's slack, the output gain, the offset (the bias's and the slack's) taken out. */
JIM_INLINE q31 grind_step(q31 x, grind_state *g_state, q15 drive, q31 bias, q31 rest, q31 gap, q15 out_gain,
                          q15 grind_v)
{
    q31 g = q31_mul_q15(x, drive);
    g = q31_add_sat(g, g);
    g = q31_add_sat(g, g);
    g = q31_add_sat(g, g);
    g = q31_add_sat(g, g);         /* the gain, saturating */
    g = q31_soft_clip(q31_add_sat(g, bias));
    g = q31_soft_clip(q31_add_sat(g, q31_mul_q15(g, grind_v))); /* the power stage: 1 + v */
    g = q31_sub_sat(g, rest);      /* silence is 0: no step at a note's start or as the bias moves */
    q31 y = g_state->slack;
    if (g > q31_add_sat(y, gap)) {
        y = g - gap;
    } else if (g < q31_sub_sat(y, gap)) {
        y = g + gap;
    }
    g_state->slack = y;
    const q31 out = q31_mul_q15(y, out_gain);
    const q31 hp = out - g_state->x1 + g_state->y1 - (g_state->y1 >> DC_SHIFT);
    g_state->x1 = out;
    g_state->y1 = hp;
    return hp;
}

/*
 * The audio-rate voice, in passes over at most TICK samples. One loop doing everything has more live values than the
 * Blackfin has registers, and GCC spills (E8); a few tight loops each fit in registers, at the price of a buffer
 * that stays in L1.
 */
static void render_voice(const gears_state *s, voice *v, q31 *restrict left, q31 *restrict right, uint32_t frames)
{
    q31 buffer[TICK];

    /* Pass 1: the oscillators, both in one loop when the second sounds (the buffer written once), then the sub added in
     * when it sounds (a whole wave's two oscillators in one loop; a blend's apart, below). Each at half its +-0.5 (the
     * three together +-0.75 at most, nominally), leaving the filter headroom for its resonance; the narrow pulse's
     * peak is higher, so the sums saturate. The span is the same for the whole tick, so the branch is outside. */
    {
        jim_phase p1 = v->phase1, p2 = v->phase2;
        const uint32_t inc1 = v->increment1, inc2 = v->increment2, width = s->width;
        const jim_blep_norm n1 = v->norm1, n2 = v->norm2;
        const q15 morph = s->morph, level2 = s->osc2_level;
#define OSC_PASS(ONE)                                                                                                 \
    if (level2 > 0) {                                                                                                 \
        for (uint32_t i = 0; i < frames; i++, p1 += inc1, p2 += inc2) {                                              \
            buffer[i] = q31_add_sat(ONE(p1, inc1, n1) >> 1, q31_mul_q15(ONE(p2, inc2, n2) >> 1, level2));          \
        }                                                                                                             \
    } else {                                                                                                          \
        for (uint32_t i = 0; i < frames; i++, p1 += inc1) {                                                          \
            buffer[i] = ONE(p1, inc1, n1) >> 1;                                                                       \
        }                                                                                                             \
        p2 += inc2 * frames; /* silent, but in step: no jump when it fades in */                                     \
    }
/* A blend (two waveforms an oscillator) has too many live values for one loop of both: each its own loop (the
 * simulator, a voice-sample: the saw-square span 207 against 211 in one loop, the pulse 178 against 196). */
#define OSC_PASS_SPLIT(ONE)                                                                                           \
    for (uint32_t i = 0; i < frames; i++, p1 += inc1) {                                                              \
        buffer[i] = ONE(p1, inc1, n1) >> 1;                                                                           \
    }                                                                                                                 \
    if (level2 > 0) {                                                                                                 \
        for (uint32_t i = 0; i < frames; i++, p2 += inc2) {                                                          \
            buffer[i] = q31_add_sat(buffer[i], q31_mul_q15(ONE(p2, inc2, n2) >> 1, level2));                        \
        }                                                                                                             \
    } else {                                                                                                          \
        p2 += inc2 * frames;                                                                                          \
    }
#define SINE_(p, inc, n) (jim_sine_at(p) >> 1)
#define SAW_(p, inc, n) (jim_blep_saw(p, inc, n) >> 1)
#define TRI_(p, inc, n) (jim_blamp_tri(p, inc, n) >> 1)
#define SINE_TRI_(p, inc, n) osc_sine_tri(p, inc, n, morph)
#define TRI_SAW_(p, inc, n) osc_tri_saw(p, inc, n, morph)
#define SAW_SQUARE_(p, inc, n) osc_saw_square(p, inc, n, morph)
#define PULSE_(p, inc, n) osc_pulse(p, inc, n, width)
        switch (s->span) {
        case SPAN_SINE_TRI:
            if (morph == 0) {
                OSC_PASS(SINE_)
            } else {
                OSC_PASS_SPLIT(SINE_TRI_)
            }
            break;
        case SPAN_TRI_SAW:
            if (morph == 0) {
                OSC_PASS(TRI_)
            } else {
                OSC_PASS_SPLIT(TRI_SAW_)
            }
            break;
        case SPAN_SAW_SQUARE:
            if (morph == 0) {
                OSC_PASS(SAW_)
            } else {
                OSC_PASS_SPLIT(SAW_SQUARE_)
            }
            break;
        default:
            OSC_PASS_SPLIT(PULSE_)
            break;
        }
#undef OSC_PASS
#undef OSC_PASS_SPLIT
#undef SINE_
#undef SAW_
#undef TRI_
#undef SINE_TRI_
#undef TRI_SAW_
#undef SAW_SQUARE_
#undef PULSE_
        v->phase1 = p1;
        v->phase2 = p2;
    }
    {
        jim_phase p = v->phase_sub;
        const uint32_t inc = v->increment_sub;
        if (s->sub_level > 0) {
            const jim_blep_norm n = v->norm_sub;
            const q15 level = s->sub_level;
            for (uint32_t i = 0; i < frames; i++, p += inc) {
                buffer[i] = q31_add_sat(buffer[i], q31_mul_q15(osc_pulse(p, inc, n, HALF_CYCLE) >> 1, level));
            }
        } else {
            p += inc * frames;
        }
        v->phase_sub = p;
    }

    /* Pass 2: the voice's level (ramped), then grind, then the filter, in place. */
    {
        jim_svf filter = v->filter;
        const jim_svf_coefs coefs = v->coefs;
        grind_state grind = v->grind;
        q31 level = v->level;
        const q31 step = v->level_step, gap = s->gap, bias = s->bias, rest = s->rest;
        const q15 drive = s->drive, out_gain = s->out, grind_v = s->grind_v;
        if (!s->grind) {
            for (uint32_t i = 0; i < frames; i++, level += step) {
                buffer[i] = jim_svf_lowpass(&filter, &coefs, q31_mul_q31(buffer[i], level));
            }
        } else {
            for (uint32_t i = 0; i < frames; i++, level += step) {
                buffer[i] = jim_svf_lowpass(&filter, &coefs,
                                            grind_step(q31_mul_q31(buffer[i], level), &grind, drive, bias, rest, gap, out_gain,
                                                       grind_v));
            }
        }
        v->filter = filter;
        v->grind = grind;
        v->level = level;
    }

    /* Pass 3: the place in the stereo field, accumulated into the outputs. */
    {
        const q31 gain_l = v->gain_l, gain_r = v->gain_r;
        for (uint32_t i = 0; i < frames; i++) {
            left[i] = q31_add_sat(left[i], q31_mul_q31(buffer[i], gain_l));
            right[i] = q31_add_sat(right[i], q31_mul_q31(buffer[i], gain_r));
        }
    }
}

/* log2 of x in Q8 (the fraction linear between powers of two, within 0.09); 0 for x < 2. A loop, not a library
 * call: once a block. */
static uint32_t log2_q8(uint32_t x)
{
    if (x < 2u) {
        return 0;
    }
    uint32_t e = 0;
    while (x >> (e + 1u)) {
        e++;
    }
    const uint32_t frac = e >= 8u ? (x >> (e - 8u)) & 255u : (x << (8u - e)) & 255u;
    return (e << 8) + frac;
}

/* 2^(x / 256) in Q8 for x 0..768 (within 0.3 %: a quadratic for the fraction). */
static int32_t exp2_q8(int32_t x)
{
    const int32_t e = x >> 8, f = x & 255;
    const int32_t frac = 256 + ((f * (168 + ((f * 88) >> 8))) >> 8); /* 1 + f (0.656 + 0.344 f) */
    return frac << e;
}

#define SPIN_TOP 2280    /* 1.5 turns a second: spin a sample = rate / 1024 */
#define LOUD_FLOOR 1541  /* log2 Q8 of 65 (Q15): -54 dB; five octaves on, -24 dB (loud playing) */
#define PITCH_FLOOR 1480 /* log2 Q8 of 55 Hz; five octaves on, 1760 Hz */

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *left, q31 *right,
                    uint32_t frames)
{
    (void)in_left; /* a synth: no input (ADR 0007) */
    (void)in_right;
    gears_state *s = state;
    if (jim_expression_changed(&s->style)) {
        /* the settings only (a shallow call: process()'s stack is counted): what a change leaves for the voices (a
         * play mode changed lets them all go, a unison voice moved) is theirs at the next control tick, and the news
         * is still there for the next event's follow() */
        (void)JIM_EXPRESSION_FOLLOW(&s->shared, s->style.state);
    }
    if (s->turning_left) {
        s->turning_left = s->turning_left > frames ? s->turning_left - frames : 0;
        if (!s->turning_left) {
            s->turning = GEARS_PART_NONE;
        }
    }
    for (uint32_t n = 0; n < frames; n++) {
        left[n] = 0;
        right[n] = 0;
    }
    uint32_t done = 0;
    while (done < frames) {
        uint32_t span = TICK - s->tick_pos;
        if (span > frames - done) {
            span = frames - done;
        }
        for (size_t i = 0; i < VOICES; i++) {
            if (s->voices[i].active) {
                render_voice(s, &s->voices[i], left + done, right + done, span);
            }
        }
        done += span;
        s->tick_pos += span;
        if (s->tick_pos == TICK) {
            s->tick_pos = 0;
            control_tick(s);
        }
    }
    /* E178 (the owner): the screen's driver turns with what is heard, not with the keys: as loud and as high as the
     * sound is. The level is the output's own (its mean, this block); the pitch is the sounding voices' frequencies,
     * each weighted by its level now (a key held over a silent envelope weighs nothing). Both are smoothed over about
     * 0.2 s: two detuned oscillators beat, and the level swings 10 dB several times a second (the output's zero
     * crossings, tried first, read a C3 as anything from 98 to 315 Hz; and following each beat, the gears lurched).
     * Each is placed on its scale, the level in decibels from -54 (still) to -24 (full; a four-note chord is about
     * -27, a note about -33), the pitch by octaves from 55 Hz to 1760 Hz, and the speed grows exponentially along both
     * (the owner): slow for quiet, low sound, faster and faster as it gets louder and higher. Along the level,
     * 2^(3x) - 1 over 7; along the pitch, 0.35 to all of it, 2^(2x) - 1 over 3. At most 1.5 turns a second: faster,
     * the teeth pass more than half a tooth a frame at the panel's 42 and seem to run back; a note about 0.35, a chord
     * about 0.6, a high chord about 0.9. */
    if (frames) {
        uint32_t sum = 0;
        for (uint32_t n = 0; n < frames; n++) {
            const int32_t mono = (left[n] >> 1) + (right[n] >> 1);
            sum += (uint32_t)((mono < 0 ? -mono : mono) >> 16);
        }
        uint32_t weight = 0, weighted = 0;
        for (size_t i = 0; i < VOICES; i++) {
            if (s->voices[i].active) {
                const uint32_t w = (uint32_t)(s->voices[i].level >> 20); /* 0..2047 */
                const uint32_t hz = ((s->voices[i].increment1 >> 16) * JIM_SAMPLE_RATE) >> 16;
                weight += w;
                weighted += w * (hz > 20000u ? 20000u : hz);
            }
        }
        const int32_t level = (int32_t)(sum / frames), pitch = weight ? (int32_t)(weighted / weight) : s->pitch;
        const int32_t k = (int32_t)frames * 7; /* Q16: frames / 0.2 s of them */
        s->heard_x += ((((level << 8) - s->heard_x) >> 4) * k) >> 12; /* Q8 more, so small steps aren't lost */
        s->pitch_x += ((((pitch << 8) - s->pitch_x) >> 4) * k) >> 12;
        s->heard = (q15)(s->heard_x >> 8);
        s->pitch = s->pitch_x >> 8;
        /* signed: below the floor is below zero (unsigned, it wrapped to a huge value and quiet, low sound turned the
         * gears at full speed) */
        int32_t loud = (((int32_t)log2_q8((uint32_t)s->heard) - LOUD_FLOOR) * 51) >> 8; /* 0..256, five octaves */
        int32_t high = (((int32_t)log2_q8((uint32_t)s->pitch) - PITCH_FLOOR) * 51) >> 8;
        loud = loud < 0 ? 0 : loud > 256 ? 256 : loud;
        high = high < 0 ? 0 : high > 256 ? 256 : high;
        const int32_t up_loud = ((exp2_q8(3 * loud) - 256) * 37) >> 8;  /* (2^(3x) - 1) / 7, 0..256 */
        const int32_t up_high = ((exp2_q8(2 * high) - 256) * 85) >> 8;  /* (2^(2x) - 1) / 3, 0..256 */
        const int32_t rate = (SPIN_TOP * up_loud * (90 + ((up_high * 166) >> 8))) >> 16; /* 0.35 + 0.65 x it */
        s->spin += (rate * (int32_t)frames) >> 10;
        while (s->spin >= GEARS_SPIN_PERIOD) {
            s->spin -= GEARS_SPIN_PERIOD;
        }
    }
}

/* ---- The screen (screen.c draws it). ---- */

static JIM_COLD q15 clamped(int32_t v)
{
    return (q15)(v < 0 ? 0 : v > Q15_MAX ? Q15_MAX : v);
}

static JIM_COLD gears_picture picture_of(const gears_state *s)
{
    return (gears_picture){
        .span = s->span,
        .morph = s->morph,
        .width = s->width,
        .cutoff = clamped(((s->cutoff - CUTOFF_LOW) * 32768) / CUTOFF_SPAN),
        .detune = clamped((s->detune * 32768) / DETUNE_PER_STEP),
        .heard = s->heard,
        .grind = s->grind ? s->grind_v : 0,
        .sub = s->sub_level,
        .resonance = s->resonance,
        .spin = s->spin,
        .frame = s->frame,
        .turning = s->turning,
        .camera = s->camera,
    };
}

/* One frame of the camera's glide: a fifth of the way there (about a quarter second to settle at the panel's 42
 * frames a second), the last steps whole so it lands. */
static JIM_COLD int32_t glide(int32_t at, int32_t to)
{
    const int32_t d = to - at;
    return d / 5 ? at + d / 5 : to;
}

static JIM_COLD int aimed(const gears_state *s)
{
    const gears_picture p = picture_of(s);
    const gears_camera want = gears_picture_aim(&p);
    return s->camera.zoom == want.zoom && s->camera.x == want.x && s->camera.y == want.y;
}

/* The art, above the bottom bar, redrawn every frame while it turns (E170: in the frame itself, no kept picture),
 * and notes for `expect ui` (ui-kit.md: a module's own screen is recorded too): the teeth's wave, how many gears, the
 * part being turned. */
static JIM_COLD void draw(const void *state, const struct jim_canvas *canvas)
{
    const gears_state *s = state;
    const gears_picture p = picture_of(s);
    gears_draw_picture(&p, canvas); /* the art's rows only (screen.c) */
    static const char *const waves[] = { "sine", "triangle", "saw", "square" };
    static const char *const parts[] = { "none", "blue", "green", "white", "orange" };
    const char count[2] = { (char)('0' + gears_picture_count(&p)), 0 };
    const jim_rect a = jim_ui_safe(); /* the art, where it can be seen */
    const int w = a.x1 - a.x0, h = (a.y1 < GEARS_ART_ROWS ? a.y1 : GEARS_ART_ROWS) - a.y0;
    jim_ui_note("gears.teeth", s->span == SPAN_SQUARE_PULSE && s->morph ? "pulse" : s->morph ? "between" : waves[s->span],
                a.x0, a.y0, w, h);
    jim_ui_note("gears.gears", count, a.x0, a.y0, w, h);
    jim_ui_note("gears.turning", parts[s->turning], a.x0, a.y0, w, h);
}

/* Redrawn while the picture moves (E201): the driver turned since the last frame, sparks flying (they flicker each
 * frame), or a part's name showing or just gone. Voices on but silent (a held key over a finished envelope, a
 * release's tail under -54 dB) turn nothing: the picture is still and not redrawn. */
static JIM_COLD int animating(const void *state)
{
    const gears_state *s = state;
    if (s->turning != GEARS_PART_NONE || s->shown != GEARS_PART_NONE || s->spin != s->drawn_spin || !aimed(s)) {
        return 1;
    }
    for (size_t i = 0; i < VOICES; i++) {
        if (s->voices[i].active) {
            const gears_picture p = picture_of(s);
            return p.grind > GEARS_SPARKS && p.heard > 160; /* the sparks (screen.c) */
        }
    }
    return 0;
}

static JIM_COLD void idle(void *state)
{
    gears_state *s = state;
    s->frame++;
    s->fresh = false;
    s->shown = s->turning;
    s->drawn_spin = s->spin; /* the frame about to be drawn shows this turn */
    const gears_picture p = picture_of(s);
    const gears_camera want = gears_picture_aim(&p);
    s->camera = s->camera.zoom ? (gears_camera){ glide(s->camera.zoom, want.zoom), glide(s->camera.x, want.x),
                                                 glide(s->camera.y, want.y) } : want;
}

/* The shape's value where the saw is whole: a half (sine 0, triangle a quarter, square three quarters, the narrowest
 * pulse at the top). No factory presets while the engine is prototyped (the owner, 2026-12-06). */
#define SAW 16384


static const char *const notes[JIM_HELP_LINES] = {
    "grind: a tube driven hard: it opens the filter",
    "past half it chokes, shakes and breaks up",
};

const jim_module jim_engine_gears = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_SYNTH,
    .id = "org.jimos.gears",
    .name = "gears",
    .state_size = sizeof(gears_state),
    .state_align = _Alignof(gears_state),
    .params = {
        { "shape", SAW },
        { "cutoff", 14000 },
        { "detune", 9000 },
        { "grind", 0 },
        { "sub", 0 },
        { "resonance", 12000 },
        { 0, 0 },          /* none: the filter envelope went (2026-12-12) */
        { 0, 0 },          /* none: grind's place went (2026-12-12): always before the filter */
    },
    .help = { notes[0], notes[1] },
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .draw = draw,
    .animating = animating,
    .idle = idle,
};
