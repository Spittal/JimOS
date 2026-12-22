/*
 * The mixer (issue #39, ADR 0009): the multitrack's tracks, each at its level and pan, plus the live sound,
 * into one stereo signal. Kind JIM_MODULE_MIXER, in the mixer slot between the multitrack and the master.
 *
 * One track at a time (the owner, 2026-12-04): the number keys 1-8 choose it, left and right step through them (T1-T4
 * stay the mixer key's pages: the mixer, the master's EQ, effects and modulators). E350 (the owner, 2026-12-10:
 * "orange should be volume on mixer, white pan"): orange is the chosen track's level, 0-99, white its pan, blue and
 * green its sends to the master's two send effects, 0-99 (kept and saved). E357: a send is post-fader and
 * post-pan, added into the sends service's bus while that send has an effect (a bus is null otherwise: nothing is
 * spent on it), its gain ramping as the level's does. The multitrack declares how many tracks it
 * has (the tracks service's `count`). Every control is endless (the mixer keeps its own values), and save/load keep them.
 *
 * E353: a stereo pair (the tracks service's `stereo`, the multitrack's word: tracks 2p and 2p + 1 linked) plays hard
 * left and right, its first track the left at the track's level and its second the right, so a pair recorded from the
 * live sound plays back as it was heard. Orange on either moves both levels together (to the chosen one's, turned);
 * white is the pair's balance, -50..+50 (kept as its left track's pan: the right's own pan waits for the pair to be
 * unlinked), the far side falling linearly to nothing at either end, the near side at its level. The sends stay each
 * track's.
 *
 * The arithmetic. A track arrives as Q31 holding a 16-bit sample shifted up by 16 (the tape: its sample times its own
 * gain, Q12, shifted up by 4). The tracks are summed into an accumulator for each side in units of 2^-12 of a 16-bit
 * sample. At level 99 and the centre the gain is exactly one and a track adds x >> 4, no multiply: a mix left at its
 * defaults is the tape's own sum, bit for bit (test_mixer). Otherwise a track's 16-bit sample (x >> 16) is multiplied
 * by its gain (Q14, up to +3 dB) in one 16x16 multiply. The tape's sound is 16-bit, so the mix of the tracks is too,
 * saturated as the tape saturates; the live sound is added in full Q31 (it no longer passes through the tape).
 *
 * Track by track over a chunk of 64 frames (accumulators in the state), so a track's gains stay in registers: about
 * 4x faster than frame by frame (the mixer benchmark then; now `jimos module bench mixer`). Gains move to a new level or pan over about 12 ms, a frame at a time,
 * so turning makes no zipper noise and the result doesn't depend on the block size.
 *
 * Fixed point throughout; no 64-bit products, no division on the audio path (AGENTS.md).
 */
#include "jim/engines/mixer.h"

#include "gains.h"
#include "jim/dsp/smooth.h"
#include "jim/ui.h"

#define TRACKS_MAX JIM_MIXER_TRACKS_MAX
#define LEVEL_TOP (MIXER_LEVELS - 1)
#define UNITY 16384               /* Q14 */
#define RAMP 32                   /* a gain moves at most this a frame: 0 to unity in 512 frames, 11.6 ms */
#define CHUNK 64u                 /* frames mixed track by track at a time */
#define PEAK_STRIDE 4u            /* the meters look at every 4th frame */

typedef struct {
    int32_t acc[2][CHUNK];        /* the chunk's sums, left and right, in 2^-12 of a 16-bit sample */
    const jim_tracks_status *tracks; /* the tracks service's state (E285): how many the multitrack has, and in
                                      * process() this chunk's buffers; null: no tracks */
    const jim_sends_status *sends; /* E357: the send buses (the sends service), or null */
    uint32_t selected;            /* the track blue and green reach */
    uint32_t level_shown;         /* frames left of the chosen track's level shown by its meter, after it was turned */
    uint8_t level[TRACKS_MAX];    /* 0-99 */
    int8_t pan[TRACKS_MAX];       /* -50..+50 */
    uint8_t send[2][TRACKS_MAX];  /* E350: to the master's send effects 1 and 2, 0-99 (0: none) */
    int16_t target[TRACKS_MAX][2]; /* gains, left and right, Q14, where the controls are */
    int16_t gain[TRACKS_MAX][2];  /* gains now, moving to the target */
    int16_t send_gain[2][TRACKS_MAX]; /* E357: each send's gain now (Q15), moving to its level's */
    q31 peak[TRACKS_MAX];         /* each track's level for its meter (the screen's only) */
    uint8_t stereo;               /* E353: the pairs the gains were aimed for (the tracks service's `stereo`, as last seen
                                   * by process(): it re-aims when that changes) */
} mixer_state;

/* E353: whether track t is half of a stereo pair (as process() last saw them). */
static int paired(const mixer_state *s, unsigned t)
{
    return t < 16u && ((s->stereo >> (t >> 1)) & 1u);
}

/* A pair's balance's gain for one side, Q14: unity at the centre and on the side turned towards, else falling
 * linearly to 0 at the far end (16384 / 50 is 327.68: 328, clamped). */
static int32_t balance_gain(int balance, unsigned right)
{
    const int away = right ? -balance : balance; /* how far the balance is turned away from this side */
    const int32_t g = UNITY - (away > 0 ? away * 328 : 0);
    return g < 0 ? 0 : g;
}

static void aim(mixer_state *s, unsigned t)
{
    const int16_t *pan = mixer_pan_gain[s->pan[t] + MIXER_PAN_MAX];
    int16_t pair[2]; /* E353: a pair's track on its own side only, at the pair's balance */
    if (paired(s, t)) {
        const unsigned right = t & 1u;
        pair[right] = (int16_t)balance_gain(s->pan[t & ~1u], right);
        pair[!right] = 0;
        pan = pair;
    }
    for (unsigned side = 0; side < 2u; side++) {
        s->target[t][side] = s->level[t] == LEVEL_TOP ? pan[side]
                                                      : (int16_t)((q31_mul_q15(mixer_level_gain[s->level[t]], pan[side]) + 0x8000) >> 16);
    }
}

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    mixer_state *s = state;
    s->tracks = config && config->tracks ? config->tracks->state : 0;
    s->sends = config && config->sends ? config->sends->state : 0;
    s->selected = 0;
    s->stereo = s->tracks ? s->tracks->stereo : 0u;
    for (unsigned t = 0; t < TRACKS_MAX; t++) {
        s->level[t] = LEVEL_TOP;
        s->pan[t] = 0;
        s->send[0][t] = s->send[1][t] = 0;
        s->send_gain[0][t] = s->send_gain[1][t] = 0;
        aim(s, t);
        s->gain[t][0] = s->target[t][0];
        s->gain[t][1] = s->target[t][1];
        s->peak[t] = 0;
    }
}

/* The multitrack's tracks, as many as the mixer keeps. */
static uint32_t track_count(const mixer_state *s)
{
    const uint32_t count = s->tracks ? s->tracks->count : 0u;
    return count < TRACKS_MAX ? count : TRACKS_MAX;
}

/* A track chosen, if the multitrack has it. */
static void choose(mixer_state *s, int t)
{
    const int n = (int)track_count(s);
    if (t >= 0 && t < n) {
        s->selected = (uint32_t)t;
    }
}

static void handle_event(void *state, const jim_event *e)
{
    mixer_state *s = state;
    if (e->type == JIM_EVENT_KEY) {
        if (!e->velocity) {
            return;
        }
        if (e->param >= JIM_MKEY_S1 && e->param <= JIM_MKEY_S8) { /* the number keys: tracks 1-8 */
            choose(s, (int)(e->param - JIM_MKEY_S1));
        } else if (e->param == JIM_MKEY_LEFT || e->param == JIM_MKEY_RIGHT) { /* a track back or on */
            choose(s, (int)s->selected + (e->param == JIM_MKEY_RIGHT ? 1 : -1));
        }
        return;
    }
    if (e->type != JIM_EVENT_TURN || e->param > 3u) {
        return;
    }
    const unsigned t = s->selected;
    if (t >= track_count(s)) {
        return;
    }
    const int32_t detents = e->value;
    if (e->param <= 1u) { /* blue, green: the sends */
        const int32_t v = (int32_t)s->send[e->param][t] + detents;
        s->send[e->param][t] = (uint8_t)(v < 0 ? 0 : v > LEVEL_TOP ? LEVEL_TOP : v);
        return;
    }
    /* E353: a stereo pair's two together: both levels, and its balance (the left track's pan) */
    const unsigned t0 = paired(s, t) ? t & ~1u : t, t1 = paired(s, t) ? t0 + 1u : t;
    if (e->param == 3u) { /* orange: the level */
        const int32_t v = (int32_t)s->level[t] + detents;
        s->level[t0] = s->level[t1] = (uint8_t)(v < 0 ? 0 : v > LEVEL_TOP ? LEVEL_TOP : v);
        s->level_shown = JIM_SAMPLE_RATE; /* its number by its meter, a second */
    } else { /* white: the pan */
        const int32_t v = (int32_t)s->pan[t0] + detents;
        s->pan[t0] = (int8_t)(v < -MIXER_PAN_MAX ? -MIXER_PAN_MAX : v > MIXER_PAN_MAX ? MIXER_PAN_MAX : v);
    }
    aim(s, t0);
    aim(s, t1);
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
                          uint32_t count, uint32_t silent, uint32_t at, q31 *out_left, q31 *out_right, uint32_t n)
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
        if ((silent >> t & 1u) && gl == tl && gr == tr) {
            continue; /* nothing to add, no gain moving */
        }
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
                gl = jim_ramp(gl, tl, RAMP);
                gr = jim_ramp(gr, tr, RAMP);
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

/* A send's gain for its level (Q15): the level's curve, 0 silent. */
JIM_INLINE int32_t send_target(const mixer_state *s, unsigned k, unsigned t)
{
    return s->send[k][t] ? (int32_t)(mixer_level_gain[s->send[k][t]] >> 16) : 0;
}

/* E357: each track's sends into the buses that have an effect: post-fader and post-pan (its gains at the chunk's end),
 * one 16x16 multiply a side a frame, the send's own gain ramping a step a frame. */
static HOT void send_chunk(mixer_state *s, q31 *const *tracks, uint32_t count, uint32_t silent, uint32_t at,
                           uint32_t n)
{
    for (unsigned k = 0; k < 2u; k++) {
        q31 *bl = s->sends->bus[k][0], *br = s->sends->bus[k][1];
        if (!bl || !br) {
            continue;
        }
        bl += at;
        br += at;
        for (uint32_t t = 0; t < count; t++) {
            const int32_t target = send_target(s, k, t);
            int32_t g = s->send_gain[k][t];
            if (g == target && (!g || (silent >> t & 1u))) {
                continue;
            }
            const q31 *restrict x = tracks[t] + at;
            const int32_t gl = s->gain[t][0], gr = s->gain[t][1];
            for (uint32_t i = 0; i < n; i++) {
                g = jim_ramp(g, target, RAMP);
                const int32_t v = (int16_t)(x[i] >> 16);
                int32_t wl = v * ((gl * g) >> 15), wr = v * ((gr * g) >> 15); /* the sample at Q14: under 2^30 */
                wl = wl > 0x1FFFFFFF ? 0x1FFFFFFF : wl < -0x20000000 ? -0x20000000 : wl;
                wr = wr > 0x1FFFFFFF ? 0x1FFFFFFF : wr < -0x20000000 ? -0x20000000 : wr;
                bl[i] = q31_add_sat(bl[i], (q31)((uint32_t)wl << 2));
                br[i] = q31_add_sat(br[i], (q31)((uint32_t)wr << 2));
            }
            s->send_gain[k][t] = (int16_t)g;
        }
    }
}

/* The tracks lent for this chunk (the tracks service, E285) and the live sound, mixed; with none lent (no multitrack,
 * or nothing to mix), the live sound passes. */
static HOT void process(void *state, const q31 *in_left, const q31 *in_right, q31 *out_left, q31 *out_right,
                        uint32_t frames)
{
    mixer_state *s = state;
    const uint32_t count = s->tracks ? s->tracks->lent : 0u;
    if (!count) {
        for (uint32_t i = 0; i < frames; i++) {
            out_left[i] = in_left ? in_left[i] : 0;
            out_right[i] = in_right ? in_right[i] : 0;
        }
        return;
    }
    if (s->tracks->stereo != s->stereo) { /* E353: pairs linked or unlinked: every gain aimed again (and ramped) */
        s->stereo = s->tracks->stereo;
        for (unsigned t = 0; t < TRACKS_MAX; t++) {
            aim(s, t);
        }
    }
    q31 *const *tracks = s->tracks->track;
    const uint32_t silent = s->tracks->silent ? *s->tracks->silent : 0u;
    for (uint32_t at = 0; at < frames; at += CHUNK) {
        const uint32_t n = frames - at < CHUNK ? frames - at : CHUNK;
        mix_chunk(s, in_left, in_right, tracks, count, silent, at, out_left, out_right, n);
        if (s->sends && s->sends->lent) {
            send_chunk(s, tracks, count < TRACKS_MAX ? count : TRACKS_MAX, silent, at, n);
        }
    }
    const uint32_t kept = count < TRACKS_MAX ? count : TRACKS_MAX;
    for (uint32_t t = 0; t < kept; t++) { /* the meters: a peak that falls by a 16th a block */
        q31 p = s->peak[t] - (s->peak[t] >> 4); /* half scale: full is 2^30 */
        for (uint32_t i = 0; !(silent >> t & 1u) && i < frames; i += PEAK_STRIDE) {
            const q31 x = tracks[t][i] >> 1, a = x < 0 ? -x : x; /* halved: no -Q31_MIN */
            p = a > p ? a : p;
        }
        s->peak[t] = p;
    }
    s->level_shown = s->level_shown > frames ? s->level_shown - frames : 0u;
}

/* ---- off the audio path ---- */

/* The controls, named for the track chosen (help, and the host's labels). */
#define TRACK_PARAMS(a)                                                                                                \
    { { "send 1, " #a, 0 }, { "send 2, " #a, 0 }, { "pan " #a, 0 }, { "level " #a, 0 }, { 0, 0 }, { 0, 0 },         \
      { 0, 0 }, { 0, 0 } }
static const jim_param_info track_params[TRACKS_MAX][JIM_PARAM_COUNT] = {
    TRACK_PARAMS(1), TRACK_PARAMS(2), TRACK_PARAMS(3), TRACK_PARAMS(4), TRACK_PARAMS(5), TRACK_PARAMS(6),
    TRACK_PARAMS(7), TRACK_PARAMS(8), TRACK_PARAMS(9), TRACK_PARAMS(10), TRACK_PARAMS(11), TRACK_PARAMS(12),
    TRACK_PARAMS(13), TRACK_PARAMS(14), TRACK_PARAMS(15), TRACK_PARAMS(16),
};
/* E353: a stereo pair's, named for both its tracks; white its balance */
#define PAIR_PARAMS(a, b, c)                                                                                           \
    { { "send 1, " #a, 0 }, { "send 2, " #a, 0 }, { "balance " #b "-" #c, 0 }, { "level " #b "-" #c, 0 }, { 0, 0 },     \
      { 0, 0 }, { 0, 0 }, { 0, 0 } }
static const jim_param_info pair_params[TRACKS_MAX][JIM_PARAM_COUNT] = {
    PAIR_PARAMS(1, 1, 2), PAIR_PARAMS(2, 1, 2), PAIR_PARAMS(3, 3, 4), PAIR_PARAMS(4, 3, 4), PAIR_PARAMS(5, 5, 6),
    PAIR_PARAMS(6, 5, 6), PAIR_PARAMS(7, 7, 8), PAIR_PARAMS(8, 7, 8), PAIR_PARAMS(9, 9, 10), PAIR_PARAMS(10, 9, 10),
    PAIR_PARAMS(11, 11, 12), PAIR_PARAMS(12, 11, 12), PAIR_PARAMS(13, 13, 14), PAIR_PARAMS(14, 13, 14),
    PAIR_PARAMS(15, 15, 16), PAIR_PARAMS(16, 15, 16),
};
static const char *const no_taps[JIM_TAP_COUNT] = { 0 };
static const char *const help_lines[JIM_HELP_LINES] = { "levels 0-99, 99 is unity", "pan: constant power",
                                                        "sends: to the master's send effects",
                                                        "a stereo pair: white is its balance" };
static const jim_key_help key_help[] = {
    { JIM_MKEY_S1, "track 1", 0 }, { JIM_MKEY_S2, "track 2", 0 }, { JIM_MKEY_S3, "track 3", 0 },
    { JIM_MKEY_S4, "track 4", 0 }, { JIM_MKEY_S5, "track 5", 0 }, { JIM_MKEY_S6, "track 6", 0 },
    { JIM_MKEY_S7, "track 7", 0 }, { JIM_MKEY_S8, "track 8", 0 },
    { JIM_MKEY_LEFT, "track before", 0 }, { JIM_MKEY_RIGHT, "track after", 0 },
    { 0, 0, 0 },
};
static const jim_controls track_controls[TRACKS_MAX] = {
#define TRACK_CONTROLS(t) { track_params[t], no_taps, 0xFFu, help_lines, key_help }
    TRACK_CONTROLS(0), TRACK_CONTROLS(1), TRACK_CONTROLS(2), TRACK_CONTROLS(3), TRACK_CONTROLS(4), TRACK_CONTROLS(5),
    TRACK_CONTROLS(6), TRACK_CONTROLS(7), TRACK_CONTROLS(8), TRACK_CONTROLS(9), TRACK_CONTROLS(10), TRACK_CONTROLS(11),
    TRACK_CONTROLS(12), TRACK_CONTROLS(13), TRACK_CONTROLS(14), TRACK_CONTROLS(15),
#undef TRACK_CONTROLS
};
static const jim_controls pair_controls[TRACKS_MAX] = {
#define PAIR_CONTROLS(t) { pair_params[t], no_taps, 0xFFu, help_lines, key_help }
    PAIR_CONTROLS(0), PAIR_CONTROLS(1), PAIR_CONTROLS(2), PAIR_CONTROLS(3), PAIR_CONTROLS(4), PAIR_CONTROLS(5),
    PAIR_CONTROLS(6), PAIR_CONTROLS(7), PAIR_CONTROLS(8), PAIR_CONTROLS(9), PAIR_CONTROLS(10), PAIR_CONTROLS(11),
    PAIR_CONTROLS(12), PAIR_CONTROLS(13), PAIR_CONTROLS(14), PAIR_CONTROLS(15),
#undef PAIR_CONTROLS
};

static JIM_COLD const jim_controls *controls(const void *state)
{
    const mixer_state *s = state;
    const unsigned t = s->selected < TRACKS_MAX ? s->selected : 0u;
    return paired(s, t) ? &pair_controls[t] : &track_controls[t];
}

/* What it keeps: the levels, the pans, the track chosen (where the bank was), then the two sends' levels. */
#define SAVE_SENDS (2u * TRACKS_MAX + 1u)
#define SAVE_BYTES (SAVE_SENDS + 2u * TRACKS_MAX)
static JIM_COLD uint32_t save(const void *state, void *out, uint32_t max)
{
    const mixer_state *s = state;
    if (max < SAVE_BYTES) {
        return 0;
    }
    uint8_t *o = out;
    for (unsigned t = 0; t < TRACKS_MAX; t++) {
        o[t] = s->level[t];
        o[TRACKS_MAX + t] = (uint8_t)s->pan[t];
        o[SAVE_SENDS + t] = s->send[0][t];
        o[SAVE_SENDS + TRACKS_MAX + t] = s->send[1][t];
    }
    o[2u * TRACKS_MAX] = (uint8_t)s->selected;
    return SAVE_BYTES;
}

static JIM_COLD int load(void *state, const void *in, uint32_t bytes, uint16_t version)
{
    mixer_state *s = state;
    const uint8_t *b = in;
    if (version != JIM_MIXER_STATE_SAVE || bytes < SAVE_BYTES) {
        return -1;
    }
    for (unsigned t = 0; t < TRACKS_MAX; t++) {
        const int pan = (int8_t)b[TRACKS_MAX + t];
        s->level[t] = b[t] > LEVEL_TOP ? LEVEL_TOP : b[t];
        s->pan[t] = (int8_t)(pan < -MIXER_PAN_MAX ? -MIXER_PAN_MAX : pan > MIXER_PAN_MAX ? MIXER_PAN_MAX : pan);
        for (unsigned k = 0; k < 2u; k++) {
            const uint8_t v = b[SAVE_SENDS + k * TRACKS_MAX + t];
            s->send[k][t] = v > LEVEL_TOP ? LEVEL_TOP : v;
        }
        aim(s, t);
        s->gain[t][0] = s->target[t][0]; /* outside the audio graph: no ramp needed */
        s->gain[t][1] = s->target[t][1];
    }
    s->selected = b[2u * TRACKS_MAX] < track_count(s) ? b[2u * TRACKS_MAX] : 0u;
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

/* A strip a track (the owner, 2026-12-04: "VU meters and volumes similar to the tape's"): its number (the chosen one
 * orange), a meter in the track's colour (as its lane on the tape) after its level, the level a tick across it (orange,
 * the encoder's, on the chosen track) and, while turned, its number beside it; beside the meter its two sends, thin
 * bars from the bottom (blue left, green right; E350); under it the pan, a mark on a line (white on the chosen
 * track). */
static JIM_COLD void draw(const void *state, const struct jim_canvas *canvas)
{
    const mixer_state *s = state;
    const jim_canvas *c = canvas;
    const jim_rect a = jim_ui_safe();
    const int x0 = a.x0 + JIM_UI_MARGIN, x1 = a.x1 - JIM_UI_MARGIN;
    const int top = a.y0 + 6, bottom = a.y1 - JIM_UI_BAR_H - JIM_UI_ABOVE_BAR;
    char line[24], n[12];
    const unsigned shown = track_count(s);
    jim_decimal(n, (int32_t)(s->tracks ? s->tracks->count : 0u));
    jim_ui_note("mixer.tracks", n, x0, top, 1, 1);
    if (!shown) {
        jim_text(c, x0, top + 20, 2, "no tracks", JIM_UI_DIM);
        jim_ui_note("mixer.selected", "none", x0, top, 1, 1);
        return;
    }
    jim_decimal(line, (int32_t)s->selected + 1);
    jim_ui_note("mixer.selected", line, x0, top, 1, 1);

    const jim_rgb565 blue = jim_ui_encoder_colour(JIM_ENCODER_1), green = jim_ui_encoder_colour(JIM_ENCODER_2);
    const jim_rgb565 white = jim_ui_encoder_colour(JIM_ENCODER_3), orange = jim_ui_encoder_colour(JIM_ENCODER_4);
    const int w = (x1 - x0) / (int)shown;
    const int meter_w = w / 4 < 4 ? 4 : w / 4 > 8 ? 8 : w / 4;
    const int bar_top = top + JIM_GLYPH_H + 5, pan_y = bottom - 3, bar_bottom = pan_y - 6;
    const int mh = bar_bottom - bar_top;
    /* E353: a stereo pair is one strip in two: both lit when either is chosen, joined under their numbers, one
     * balance line across both */
    const unsigned sel = s->selected, sel0 = paired(s, sel) ? sel & ~1u : sel, sel1 = paired(s, sel) ? sel0 + 1u : sel;
    for (unsigned t = 0; t < shown; t++) {
        const int cx = x0 + (int)t * w + w / 2;
        const int chosen = t >= sel0 && t <= sel1, pair = paired(s, t) && (t | 1u) < shown;
        jim_decimal(n, (int32_t)t + 1);
        jim_text(c, cx - (jim_text_width(1, n) - 1) / 2, top, 1, n, chosen ? JIM_ORANGE : JIM_UI_TEXT);
        if (chosen) { /* the chosen strip, faintly lit (a pair's two as one) */
            const int lx = cx - w / 2 + 1 - (t == sel1 && sel1 > sel0 ? 2 : 0);
            jim_fill(c, lx, bar_top - 2, cx + w / 2 - 1, pan_y + 4, JIM_RGB(28, 28, 28));
        }
        if (pair && !(t & 1u)) { /* the pair joined: a bracket under its numbers, from one strip's middle to the next's */
            const int jy = top + JIM_GLYPH_H + 1;
            const jim_rgb565 jc = chosen ? JIM_ORANGE : JIM_UI_TEXT;
            jim_fill(c, cx, jy, cx + w + 1, jy + 1, jc);
            jim_fill(c, cx, jy - 1, cx + 1, jy, jc);
            jim_fill(c, cx + w, jy - 1, cx + w + 1, jy, jc);
        }
        /* the meter: the track after its level (its peak, half scale, x the level's gain), on the dB scale */
        const int mx0 = cx - meter_w / 2, mx1 = mx0 + meter_w;
        const int32_t gain16 = (int32_t)(mixer_level_gain[s->level[t]] >> 16); /* 0..32767 */
        const int32_t peak16 = (int32_t)((uint32_t)s->peak[t] >> 15);           /* 0..32767 */
        const int32_t heard = (peak16 * gain16) >> 15;
        const int filled = jim_ui_meter_db(heard, mh), tick = jim_ui_meter_db(gain16, mh);
        jim_fill(c, mx0, bar_top, mx1, bar_bottom, JIM_UI_LINE);
        if (filled > 0) {
            jim_fill(c, mx0, bar_bottom - filled, mx1, bar_bottom, heard >= 32000 ? JIM_UI_TEXT : jim_ui_track_colour(t));
        }
        const int ty = bar_bottom - tick;
        jim_fill(c, mx0 - 2, ty - 1, mx1 + 2, ty + 1, chosen ? orange : JIM_UI_DIM);
        for (unsigned k = 0; k < 2u; k++) { /* E350: the sends, thin bars either side of the meter */
            const int sh = mh * s->send[k][t] / LEVEL_TOP, sx = k ? mx1 + 4 : mx0 - 6;
            if (sh > 0) {
                jim_fill(c, sx, bar_bottom - sh, sx + 2, bar_bottom, chosen ? (k ? green : blue) : JIM_UI_DIM);
            }
        }
        if (chosen && s->level_shown && t == sel1) { /* turned: its level by the tick, on black (a pair's: once) */
            jim_decimal(n, s->level[t]);
            const int nw = jim_text_width(1, n), nx = mx1 + 4;
            int ny = ty - JIM_GLYPH_H / 2;
            ny = ny < bar_top ? bar_top : ny > bar_bottom - JIM_GLYPH_H ? bar_bottom - JIM_GLYPH_H : ny;
            jim_fill(c, nx - 1, ny - 1, nx + nw + 1, ny + JIM_GLYPH_H + 1, JIM_BLACK);
            jim_text(c, nx, ny, 1, n, orange);
        }
        /* the pan: a line with a mark on it; a pair's balance one line under both strips (drawn at the first) */
        const int px0 = cx - w / 2 + 3, px1 = cx + w / 2 - 3;
        if (!pair) {
            jim_fill(c, px0, pan_y, px1, pan_y + 1, JIM_UI_LINE);
            const int mark = cx + (px1 - px0) / 2 * s->pan[t] / MIXER_PAN_MAX;
            jim_fill(c, mark - 1, pan_y - 2, mark + 2, pan_y + 3, chosen ? white : JIM_UI_DIM);
        } else if (t & 1u) { /* at the second, after both strips' backgrounds */
            const int bx0 = px0 - w, bc = cx - w / 2, mark = bc + (px1 - bx0) / 2 * s->pan[t - 1u] / MIXER_PAN_MAX;
            const jim_rgb565 lr = chosen ? JIM_UI_TEXT : JIM_UI_DIM;
            jim_fill(c, bx0, pan_y, px1, pan_y + 1, JIM_UI_LINE);
            jim_text(c, bx0, pan_y - JIM_GLYPH_H - 2, 1, "l", lr);
            jim_text(c, px1 - jim_text_width(1, "r") + 1, pan_y - JIM_GLYPH_H - 2, 1, "r", lr);
            jim_fill(c, mark - 1, pan_y - 2, mark + 2, pan_y + 3, chosen ? white : JIM_UI_DIM);
        }
        /* for the sessions */
        char name[24];
        jim_str_copy(name, sizeof name, "mixer.level.");
        jim_decimal(n, (int32_t)t + 1);
        jim_str_append(name, sizeof name, n);
        jim_decimal(line, s->level[t]);
        jim_ui_note(name, line, mx0, bar_top, meter_w, mh);
        jim_str_copy(name, sizeof name, "mixer.pan.");
        jim_str_append(name, sizeof name, n);
        pan_text(line, sizeof line, pair ? (t & 1u ? MIXER_PAN_MAX : -MIXER_PAN_MAX) : s->pan[t]); /* a pair's: hard */
        jim_ui_note(name, line, px0, pan_y - 2, px1 - px0, 5);
        if (pair) { /* E353: the pair's balance, under each of its tracks */
            jim_str_copy(name, sizeof name, "mixer.balance.");
            jim_str_append(name, sizeof name, n);
            pan_text(line, sizeof line, s->pan[t & ~1u]);
            jim_ui_note(name, line, px0, pan_y - 2, px1 - px0, 5);
        }
        for (unsigned k = 0; k < 2u; k++) {
            jim_str_copy(name, sizeof name, k ? "mixer.send2." : "mixer.send1.");
            jim_str_append(name, sizeof name, n);
            jim_decimal(line, s->send[k][t]);
            jim_ui_note(name, line, mx0, bar_top, meter_w, mh);
        }
    }
    jim_ui_note("mixer.level_shown", s->level_shown ? "yes" : "no", x0, top, 1, 1);
    jim_decimal(n, s->stereo);
    jim_ui_note("mixer.stereo", n, x0, top, 1, 1); /* E353: the pairs, the tracks service's bits */
}

static JIM_COLD int animating(const void *state)
{
    const mixer_state *s = state;
    for (unsigned t = 0; t < TRACKS_MAX; t++) {
        if (s->peak[t]) {
            return 1;
        }
    }
    return s->level_shown != 0;
}

const jim_module jim_engine_mixer = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_MIXER,
    .id = "org.jimos.mixer",
    .name = "mixer",
    .state_size = sizeof(mixer_state),
    .state_align = _Alignof(mixer_state),
    .keys = JIM_MKEY_BIT(JIM_MKEY_S1) | JIM_MKEY_BIT(JIM_MKEY_S2) |
            JIM_MKEY_BIT(JIM_MKEY_S3) | JIM_MKEY_BIT(JIM_MKEY_S4) | JIM_MKEY_BIT(JIM_MKEY_S5) |
            JIM_MKEY_BIT(JIM_MKEY_S6) | JIM_MKEY_BIT(JIM_MKEY_S7) | JIM_MKEY_BIT(JIM_MKEY_S8) |
            JIM_MKEY_BIT(JIM_MKEY_LEFT) | JIM_MKEY_BIT(JIM_MKEY_RIGHT),
    .endless = 0xFFu, /* it keeps its own values: more than eight of them */
    .params = TRACK_PARAMS(1),
    .help = { "levels 0-99, 99 is unity", "pan: constant power", "sends: to the master's send effects",
              "a stereo pair: white is its balance" },
    .key_help = key_help,
    .state_version = JIM_MIXER_STATE_SAVE,
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .draw = draw,
    .animating = animating,
    .controls = controls,
    .save = save,
    .load = load, /* plain fields: a mixer's is given the live state too (the setup kept across restarts) */
};
