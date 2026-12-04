/*
 * The mixer (docs/plans/m5-mix.md, ADR 0009): the multitrack's tracks, each at its level and pan, plus the live sound,
 * into one stereo signal. Kind JIM_MODULE_MIXER, in the mixer slot between the multitrack and the master.
 *
 * As the OP-1's mixer (guide v2.2, 9.3, p. 30): blue, green, white and orange set four tracks' levels, 0-99; shift +
 * the same encoder their pan. The multitrack declares how many tracks it has (config.tracks), so they come in banks
 * of four: T1 pressed again on the mixer's page moves to the next bank. Every control is endless (the mixer keeps its
 * own values: there are more than eight), and save/load keep them.
 *
 * The arithmetic. A track arrives as Q31 holding a 16-bit sample shifted up by 16 (the tape: its sample times its own
 * gain, Q12, shifted up by 4). The tracks are summed into an accumulator for each side in units of 2^-12 of a 16-bit
 * sample. At level 99 and the centre the gain is exactly one and a track adds x >> 4, no multiply: a mix left at its
 * defaults is the tape's own sum, bit for bit (test_mixer). Otherwise a track's 16-bit sample (x >> 16) is multiplied
 * by its gain (Q14, up to +3 dB) in one 16x16 multiply. The tape's sound is 16-bit, so the mix of the tracks is too,
 * saturated as the tape saturates; the live sound is added in full Q31 (it no longer passes through the tape).
 *
 * Track by track over a chunk of 64 frames (accumulators in the state), so a track's gains stay in registers: about
 * 4x faster than frame by frame (bench_mixer). Gains move to a new level or pan over about 12 ms, a frame at a time,
 * so turning makes no zipper noise and the result doesn't depend on the block size.
 *
 * Fixed point throughout; no 64-bit products, no division on the audio path (AGENTS.md).
 */
#include "jim/engines/mixer.h"

#include "gains.h"
#include "jim/ui.h"

#define TRACKS_MAX JIM_MIXER_TRACKS_MAX
#define BANK 4u                   /* tracks an encoder row reaches */
#define LEVEL_TOP (MIXER_LEVELS - 1)
#define UNITY 16384               /* Q14 */
#define RAMP 32                   /* a gain moves at most this a frame: 0 to unity in 512 frames, 11.6 ms */
#define CHUNK 64u                 /* frames mixed track by track at a time */
#define PEAK_STRIDE 4u            /* the meters look at every 4th frame */

typedef struct {
    int32_t acc[2][CHUNK];        /* the chunk's sums, left and right, in 2^-12 of a 16-bit sample */
    uint32_t count;               /* the multitrack's tracks (config.tracks) */
    uint32_t bank;                /* the four tracks the encoders reach: bank * 4 .. bank * 4 + 3 */
    uint8_t level[TRACKS_MAX];    /* 0-99 */
    int8_t pan[TRACKS_MAX];       /* -50..+50 */
    int16_t target[TRACKS_MAX][2]; /* gains, left and right, Q14, where the controls are */
    int16_t gain[TRACKS_MAX][2];  /* gains now, moving to the target */
    q31 peak[TRACKS_MAX];         /* each track's level for its meter (the screen's only) */
} mixer_state;

static void aim(mixer_state *s, unsigned t)
{
    const int16_t *pan = mixer_pan_gain[s->pan[t] + MIXER_PAN_MAX];
    for (unsigned side = 0; side < 2u; side++) {
        s->target[t][side] = s->level[t] == LEVEL_TOP ? pan[side]
                                                      : (int16_t)((q31_mul_q15(mixer_level_gain[s->level[t]], pan[side]) + 0x8000) >> 16);
    }
}

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    mixer_state *s = state;
    s->count = config ? config->tracks : 0u;
    s->bank = 0;
    for (unsigned t = 0; t < TRACKS_MAX; t++) {
        s->level[t] = LEVEL_TOP;
        s->pan[t] = 0;
        aim(s, t);
        s->gain[t][0] = s->target[t][0];
        s->gain[t][1] = s->target[t][1];
        s->peak[t] = 0;
    }
}

static unsigned banks(const mixer_state *s)
{
    const uint32_t n = s->count < TRACKS_MAX ? s->count : TRACKS_MAX;
    return n ? (n + BANK - 1u) / BANK : 1u;
}

static void handle_event(void *state, const jim_event *e)
{
    mixer_state *s = state;
    if (e->type == JIM_EVENT_KEY) {
        if (e->param == JIM_MKEY_T1 && e->velocity) { /* T1 again, on the mixer's page: the next four tracks */
            s->bank = (s->bank + 1u) % banks(s);
        }
        return;
    }
    if (e->type != JIM_EVENT_TURN || e->param >= JIM_PARAM_COUNT) {
        return;
    }
    const unsigned t = s->bank * BANK + (e->param & (JIM_PARAM_SHIFT - 1u));
    if (t >= TRACKS_MAX || t >= s->count) {
        return;
    }
    const int32_t detents = e->value;
    if (e->param < JIM_PARAM_SHIFT) {
        const int32_t v = (int32_t)s->level[t] + detents;
        s->level[t] = (uint8_t)(v < 0 ? 0 : v > LEVEL_TOP ? LEVEL_TOP : v);
    } else {
        const int32_t v = (int32_t)s->pan[t] + detents;
        s->pan[t] = (int8_t)(v < -MIXER_PAN_MAX ? -MIXER_PAN_MAX : v > MIXER_PAN_MAX ? MIXER_PAN_MAX : v);
    }
    aim(s, t);
}

JIM_INLINE int32_t toward(int32_t now, int32_t target)
{
    return target > now + RAMP ? now + RAMP : target < now - RAMP ? now - RAMP : target;
}

/* The mix of the tracks, 16-bit, saturated, placed in Q31; plus the live sound in full. */
JIM_INLINE q31 out_of(q31 live, int32_t acc)
{
    int32_t v = acc >> 12;
    v = v > 32767 ? 32767 : v; /* MIN and MAX on the Blackfin */
    v = v < -32768 ? -32768 : v;
    return q31_add_sat(live, (q31)((uint32_t)v << 16));
}

#if defined(__GNUC__) && !defined(__clang__)
#define HOT __attribute__((optimize("O2")))
#else
#define HOT
#endif

/* One track at unity into a sum. */
JIM_INLINE void add_unity(int32_t *restrict sum, const q31 *restrict x, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        sum[i] = q31_add_sat(sum[i], x[i] >> 4);
    }
}

static HOT void mix_chunk(mixer_state *s, const q31 *in_left, const q31 *in_right, q31 *const *tracks,
                          uint32_t count, uint32_t at, q31 *out_left, q31 *out_right, uint32_t n)
{
    int32_t *restrict al = s->acc[0], *restrict ar = s->acc[1];
    const uint32_t kept = count < TRACKS_MAX ? count : TRACKS_MAX;
    int same = 1; /* while every track so far is at unity, the right sum is the left's: kept once */
    for (uint32_t i = 0; i < n; i++) {
        al[i] = 0;
    }
    for (uint32_t t = 0; t < count; t++) {
        const q31 *restrict x = tracks[t] + at;
        int32_t gl = t < kept ? s->gain[t][0] : UNITY, gr = t < kept ? s->gain[t][1] : UNITY;
        const int32_t tl = t < kept ? s->target[t][0] : UNITY, tr = t < kept ? s->target[t][1] : UNITY;
        if (gl == tl && gr == tr && gl == UNITY && gr == UNITY) { /* exact: the defaults are the tape's own sum */
            add_unity(al, x, n);
            if (!same) {
                add_unity(ar, x, n);
            }
            continue;
        }
        if (same) {
            for (uint32_t i = 0; i < n; i++) {
                ar[i] = al[i];
            }
            same = 0;
        }
        if (gl == tl && gr == tr) {
            for (uint32_t i = 0; i < n; i++) {
                const int32_t v = (int16_t)(x[i] >> 16); /* the 16-bit sample: one 16x16 multiply a side */
                al[i] = q31_add_sat(al[i], (v * gl) >> 2);
                ar[i] = q31_add_sat(ar[i], (v * gr) >> 2);
            }
        } else {
            for (uint32_t i = 0; i < n; i++) { /* moving: a step a frame */
                gl = toward(gl, tl);
                gr = toward(gr, tr);
                const int32_t v = (int16_t)(x[i] >> 16);
                al[i] = q31_add_sat(al[i], gl == UNITY ? x[i] >> 4 : (v * gl) >> 2);
                ar[i] = q31_add_sat(ar[i], gr == UNITY ? x[i] >> 4 : (v * gr) >> 2);
            }
            s->gain[t][0] = (int16_t)gl;
            s->gain[t][1] = (int16_t)gr;
        }
    }
    const int32_t *restrict sr = same ? al : ar;
    q31 *restrict ol = out_left + at, *restrict orr = out_right + at;
    if (in_left && in_right) {
        const q31 *il = in_left + at, *ir = in_right + at; /* may be the outputs (in place): each read first */
        for (uint32_t i = 0; i < n; i++) {
            const q31 l = il[i], r = ir[i];
            ol[i] = out_of(l, al[i]);
            orr[i] = out_of(r, sr[i]);
        }
    } else {
        for (uint32_t i = 0; i < n; i++) {
            ol[i] = out_of(0, al[i]);
            orr[i] = out_of(0, sr[i]);
        }
    }
}

static HOT void process_tracks(void *state, const q31 *in_left, const q31 *in_right, q31 *const *tracks,
                               uint32_t count, q31 *out_left, q31 *out_right, uint32_t frames)
{
    mixer_state *s = state;
    for (uint32_t at = 0; at < frames; at += CHUNK) {
        const uint32_t n = frames - at < CHUNK ? frames - at : CHUNK;
        mix_chunk(s, in_left, in_right, tracks, count, at, out_left, out_right, n);
    }
    const uint32_t kept = count < TRACKS_MAX ? count : TRACKS_MAX;
    for (uint32_t t = 0; t < kept; t++) { /* the meters: a peak that falls by a 16th a block */
        q31 p = s->peak[t] - (s->peak[t] >> 4); /* half scale: full is 2^30 */
        for (uint32_t i = 0; i < frames; i += PEAK_STRIDE) {
            const q31 x = tracks[t][i] >> 1, a = x < 0 ? -x : x; /* halved: no -Q31_MIN */
            p = a > p ? a : p;
        }
        s->peak[t] = p;
    }
}

/* Without tracks (no multitrack): the live sound passes. */
static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *out_left, q31 *out_right,
                    uint32_t frames)
{
    (void)state;
    for (uint32_t i = 0; i < frames; i++) {
        out_left[i] = in_left ? in_left[i] : 0;
        out_right[i] = in_right ? in_right[i] : 0;
    }
}

/* ---- off the audio path ---- */

/* The controls of each bank, named for its tracks (help, and the host's labels). */
#define BANK_PARAMS(a, b, c, d) \
    { { "level " #a, 0 }, { "level " #b, 0 }, { "level " #c, 0 }, { "level " #d, 0 }, \
      { "pan " #a, 0 }, { "pan " #b, 0 }, { "pan " #c, 0 }, { "pan " #d, 0 } }
static const jim_param_info bank_params[TRACKS_MAX / BANK][JIM_PARAM_COUNT] = {
    BANK_PARAMS(1, 2, 3, 4), BANK_PARAMS(5, 6, 7, 8), BANK_PARAMS(9, 10, 11, 12), BANK_PARAMS(13, 14, 15, 16),
};
static const char *const no_taps[JIM_TAP_COUNT] = { 0 };
static const char *const help_lines[JIM_HELP_LINES] = { "levels 0-99, 99 is unity", "pan: constant power", 0, 0 };
static const jim_key_help key_help[] = {
    { JIM_MKEY_T1, "next tracks", 0 },
    { 0, 0, 0 },
};
static const jim_controls bank_controls[TRACKS_MAX / BANK] = {
    { bank_params[0], no_taps, 0xFFu, help_lines, key_help },
    { bank_params[1], no_taps, 0xFFu, help_lines, key_help },
    { bank_params[2], no_taps, 0xFFu, help_lines, key_help },
    { bank_params[3], no_taps, 0xFFu, help_lines, key_help },
};

static JIM_COLD const jim_controls *controls(const void *state)
{
    const mixer_state *s = state;
    return &bank_controls[s->bank < TRACKS_MAX / BANK ? s->bank : 0u];
}

/* What it keeps: the levels, the pans, the bank. */
static JIM_COLD uint32_t save(const void *state, void *out, uint32_t max)
{
    const mixer_state *s = state;
    if (max < 2u * TRACKS_MAX + 1u) {
        return 0;
    }
    uint8_t *o = out;
    for (unsigned t = 0; t < TRACKS_MAX; t++) {
        o[t] = s->level[t];
        o[TRACKS_MAX + t] = (uint8_t)s->pan[t];
    }
    o[2u * TRACKS_MAX] = (uint8_t)s->bank;
    return 2u * TRACKS_MAX + 1u;
}

static JIM_COLD int load(void *state, const void *in, uint32_t bytes, uint16_t version)
{
    mixer_state *s = state;
    const uint8_t *b = in;
    if (version != JIM_MIXER_STATE_SAVE || bytes < 2u * TRACKS_MAX + 1u) {
        return -1;
    }
    for (unsigned t = 0; t < TRACKS_MAX; t++) {
        const int pan = (int8_t)b[TRACKS_MAX + t];
        s->level[t] = b[t] > LEVEL_TOP ? LEVEL_TOP : b[t];
        s->pan[t] = (int8_t)(pan < -MIXER_PAN_MAX ? -MIXER_PAN_MAX : pan > MIXER_PAN_MAX ? MIXER_PAN_MAX : pan);
        aim(s, t);
        s->gain[t][0] = s->target[t][0]; /* outside the audio graph: no ramp needed */
        s->gain[t][1] = s->target[t][1];
    }
    s->bank = b[2u * TRACKS_MAX] < banks(s) ? b[2u * TRACKS_MAX] : 0u;
    return 0;
}

static JIM_COLD void pan_text(char *out, int max, int pan)
{
    char n[12];
    jim_decimal(n, pan < 0 ? -pan : pan);
    jim_str_copy(out, max, pan == 0 ? "c" : pan < 0 ? "l" : "r");
    if (pan != 0) {
        jim_str_append(out, max, n);
    }
}

static JIM_COLD void draw(const void *state, const struct jim_canvas *canvas)
{
    const mixer_state *s = state;
    const jim_canvas *c = canvas;
    const jim_rect a = jim_ui_safe();
    const int x0 = a.x0 + JIM_UI_MARGIN, x1 = a.x1 - JIM_UI_MARGIN;
    const int top = a.y0 + 6, bottom = a.y1 - JIM_UI_BAR_H - JIM_UI_ABOVE_BAR;
    char line[24], n[12];
    const unsigned shown = s->count < TRACKS_MAX ? s->count : TRACKS_MAX;
    jim_decimal(n, (int32_t)s->count);
    jim_ui_note("mixer.tracks", n, x0, top, 1, 1);
    if (!shown) {
        jim_text(c, x0, top + 20, 2, "no tracks", JIM_UI_DIM);
        jim_ui_note("mixer.bank", "none", x0, top, 1, 1);
        return;
    }
    const unsigned first = s->bank * BANK, last = first + BANK > shown ? shown : first + BANK;
    jim_decimal(line, (int32_t)first + 1);
    jim_str_append(line, sizeof line, "-");
    jim_decimal(n, (int32_t)last);
    jim_str_append(line, sizeof line, n);
    jim_ui_note("mixer.bank", line, x0, top, 1, 1);

    const int w = (x1 - x0) / (int)shown;
    const int bar_w = w / 3 < 4 ? 4 : w / 3 > 14 ? 14 : w / 3;
    const int num_y = top, bar_top = top + JIM_GLYPH_H + 4, pan_y = bottom - 4;
    const int value_y = pan_y - 6 - JIM_GLYPH_H, bar_bottom = value_y - 4;
    for (unsigned t = 0; t < shown; t++) {
        const int cx = x0 + (int)t * w + w / 2;
        const int active = t >= first && t < last;
        const jim_rgb565 colour = active ? jim_ui_encoder_colour((jim_encoder)(t - first)) : JIM_UI_DIM;
        jim_decimal(n, (int32_t)t + 1);
        jim_text(c, cx - jim_text_width(1, n) / 2, num_y, 1, n, active ? JIM_UI_TEXT : JIM_UI_DIM);
        /* the level: a bar filled to it */
        const int bx0 = cx - bar_w / 2 - 2, bx1 = bx0 + bar_w;
        const int filled = (bar_bottom - bar_top) * s->level[t] / LEVEL_TOP;
        jim_frame(c, bx0, bar_top, bx1, bar_bottom, JIM_UI_LINE);
        if (filled > 0) {
            jim_fill(c, bx0, bar_bottom - filled, bx1, bar_bottom, colour);
        }
        /* the meter beside it: the track's peak */
        const int mh = (int)((uint32_t)s->peak[t] >> 23) * (bar_bottom - bar_top) / 128; /* the peak is half scale */
        jim_fill(c, bx1 + 2, bar_top, bx1 + 4, bar_bottom, JIM_BLACK);
        if (mh > 0) {
            jim_fill(c, bx1 + 2, bar_bottom - mh, bx1 + 4, bar_bottom, (uint32_t)s->peak[t] > 0x3D000000u ? JIM_RED : JIM_GREEN);
        }
        jim_decimal(n, s->level[t]);
        jim_text(c, cx - jim_text_width(1, n) / 2, value_y, 1, n, active ? colour : JIM_UI_DIM);
        /* the pan: a line with a mark on it */
        const int px0 = cx - w / 2 + 3, px1 = cx + w / 2 - 3;
        jim_fill(c, px0, pan_y, px1, pan_y + 1, JIM_UI_LINE);
        const int mark = cx + (px1 - px0) / 2 * s->pan[t] / MIXER_PAN_MAX;
        jim_fill(c, mark - 1, pan_y - 2, mark + 2, pan_y + 3, active ? colour : JIM_UI_DIM);
        /* for the sessions */
        char name[24];
        jim_str_copy(name, sizeof name, "mixer.level.");
        jim_decimal(n, (int32_t)t + 1);
        jim_str_append(name, sizeof name, n);
        jim_decimal(line, s->level[t]);
        jim_ui_note(name, line, bx0, bar_top, bar_w, bar_bottom - bar_top);
        jim_str_copy(name, sizeof name, "mixer.pan.");
        jim_str_append(name, sizeof name, n);
        pan_text(line, sizeof line, s->pan[t]);
        jim_ui_note(name, line, px0, pan_y - 2, px1 - px0, 5);
    }
}

static JIM_COLD int animating(const void *state)
{
    const mixer_state *s = state;
    for (unsigned t = 0; t < TRACKS_MAX; t++) {
        if (s->peak[t]) {
            return 1;
        }
    }
    return 0;
}

const jim_module jim_engine_mixer = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_MIXER,
    .id = "org.jimos.mixer",
    .name = "mixer",
    .state_size = sizeof(mixer_state),
    .state_align = _Alignof(mixer_state),
    .keys = JIM_MKEY_BIT(JIM_MKEY_T1),
    .endless = 0xFFu, /* it keeps its own values: more than eight of them */
    .params = BANK_PARAMS(1, 2, 3, 4),
    .help = { "levels 0-99, 99 is unity", "pan: constant power", 0, 0 },
    .key_help = key_help,
    .state_version = JIM_MIXER_STATE_SAVE,
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .process_tracks = process_tracks,
    .draw = draw,
    .animating = animating,
    .controls = controls,
    .save = save,
    .load = load, /* plain fields: given the live state too (the setup kept across restarts) */
    .flags = JIM_FLAG_LIVE_LOAD,
};
