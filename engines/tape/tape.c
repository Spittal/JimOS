/*
 * The tape (docs/plans/tape.md): T2, record and play; the tape's one velocity (T3/T4 build on it).
 *
 * Eight mono 16-bit tracks, laid out one after another in the big memory the host gives (config.bulk). The head is at
 * a whole sample `pos` plus a fraction `frac` (Q16). Each frame the head moves by the tape's velocity (Q16 samples a
 * frame): the playing speed (white) in its direction, plus the push the blue encoder gives, which friction takes
 * away block by block. Playback reads every track at the head, interpolated; recording writes the input at every whole
 * sample the head crosses, added to what is there (overdub), so what is recorded while the tape is pushed plays back
 * faster or slower, as on tape (the owner's account, 2026-12-01).
 *
 * Fixed point throughout; no 64-bit products (AGENTS.md).
 */
#include "jim/engines/tape.h"

#include "jim/ui.h"

#define TRACKS JIM_TAPE_TRACKS
#define MAP_BLOCKS 256u       /* the coarse map of where there is material: per track, bits (256 B in all: the
                               * state lives in L1, which is nearly full) */
#define UNITY 65536           /* Q16: one sample a frame */
#define PUSH_PER_DETENT 6000  /* Q16 a frame added per blue detent (a nudge of about 9% while playing) */
#define PUSH_MAX (8 * UNITY)
#define FRICTION_SHIFT 4      /* each block the push loses 1/16: gone in about 50 blocks (150 ms) */
#define FILL_MAX 16           /* whole samples written per frame at most (fast tape) */

enum { STOPPED, PLAYING, RECORDING };
enum { P_SCRUB, P_LOOP_END, P_SPEED, P_LEVEL };

typedef struct tape_state {
    int16_t *tracks;   /* TRACKS x len samples */
    uint32_t len;      /* samples a track */
    uint32_t pos;      /* the head: a whole sample */
    uint32_t frac;     /* and the fraction, Q16 */
    int32_t speed;     /* Q16, the playing speed (white) */
    int32_t push;      /* Q16, the blue encoder's push, decaying */
    int32_t written;   /* the last whole sample recording wrote, or -1 */
    q15 rec_level;     /* orange */
    q15 out_level;
    uint8_t transport; /* STOPPED, PLAYING, RECORDING */
    uint8_t track;     /* the selected track, 0..7 */
    uint8_t rec_down;  /* record held (record + play starts recording) */
    uint8_t stop_down; /* stop held (stop + left: the start; stop + right: the end of the material) */
    uint32_t end;      /* one past the last sample any track holds */
    uint8_t map[TRACKS][MAP_BLOCKS / 8];
} tape_state;

static void init(void *state, const jim_module_config *config)
{
    tape_state *s = state;
    s->tracks = config->bulk;
    s->len = config->bulk ? config->bulk_bytes / (TRACKS * sizeof(int16_t)) : 0u;
    s->speed = UNITY;
    s->written = -1;
    s->rec_level = 16384;
    s->out_level = Q15_MAX;
}

/* White: 0.5x to 2x, 1x in the middle; piecewise linear in the value. */
static int32_t speed_of(q15 v)
{
    return v < 16384 ? UNITY / 2 + v * 2 : UNITY + (v - 16384) * 4;
}

static void key(tape_state *s, const jim_event *e)
{
    const int down = e->velocity != 0, shift = e->note != 0;
    switch (e->param) {
    case JIM_MKEY_REC:
        s->rec_down = (uint8_t)down;
        break;
    case JIM_MKEY_PLAY:
        if (down) {
            s->transport = s->rec_down ? RECORDING : PLAYING; /* record + play: recording on the selected track */
            s->written = -1;
        }
        break;
    case JIM_MKEY_STOP:
        s->stop_down = (uint8_t)down;
        if (down) {
            s->transport = STOPPED;
        }
        break;
    case JIM_MKEY_LEFT:
    case JIM_MKEY_RIGHT:
        if (down && s->stop_down) { /* stop + left: the start; stop + right: the end of the last take */
            s->pos = e->param == JIM_MKEY_LEFT ? 0u : s->end < s->len ? s->end : s->len - 1u;
            s->frac = 0;
            s->push = 0;
        }
        break;
    case JIM_MKEY_T1: case JIM_MKEY_T2: case JIM_MKEY_T3: case JIM_MKEY_T4:
        if (down) { /* T1-T4 tracks 1-4; with shift 5-8 (the owner, 2026-12-01) */
            s->track = (uint8_t)(e->param - JIM_MKEY_T1 + (shift ? 4 : 0));
        }
        break;
    default:
        break;
    }
}

static void handle_event(void *state, const jim_event *e)
{
    tape_state *s = state;
    if (e->type == JIM_EVENT_KEY) {
        key(s, e);
    } else if (e->type == JIM_EVENT_TURN && e->param == P_SCRUB) {
        s->push += (int32_t)e->value * PUSH_PER_DETENT;
        s->push = s->push > PUSH_MAX ? PUSH_MAX : s->push < -PUSH_MAX ? -PUSH_MAX : s->push;
    } else if (e->type == JIM_EVENT_PARAM && e->param == P_SPEED) {
        s->speed = speed_of(e->value);
    } else if (e->type == JIM_EVENT_PARAM && e->param == P_LEVEL) {
        s->rec_level = e->value;
    }
}

static int16_t sat16(int32_t v)
{
    return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
}

static void mark(tape_state *s, uint32_t track, uint32_t at)
{
    const uint32_t block = at / (s->len / MAP_BLOCKS ? s->len / MAP_BLOCKS : 1u);
    if (block < MAP_BLOCKS) {
        s->map[track][block / 8] |= (uint8_t)(1u << (block % 8));
    }
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *out_left, q31 *out_right,
                    uint32_t frames)
{
    tape_state *s = state;
    if (!s->tracks || s->len < 2) {
        for (uint32_t i = 0; i < frames; i++) { /* no memory: the live sound passes */
            out_left[i] = in_left ? in_left[i] : 0;
            out_right[i] = in_right ? in_right[i] : 0;
        }
        return;
    }
    const int32_t velocity = (s->transport != STOPPED ? s->speed : 0) + s->push;
    int16_t *rec = s->tracks + s->track * s->len;
    for (uint32_t i = 0; i < frames; i++) {
        const q31 l = in_left ? in_left[i] : 0, r = in_right ? in_right[i] : 0;
        /* what is heard of the tape: every track at the head, interpolated */
        int32_t sum = 0;
        const uint32_t next = s->pos + 1u < s->len ? s->pos + 1u : s->pos;
        for (uint32_t t = 0; t < TRACKS; t++) {
            const int16_t *tr = s->tracks + t * s->len;
            const int32_t a = tr[s->pos], b = tr[next];
            sum += a + (((b - a) * (int32_t)(s->frac >> 1)) >> 15);
        }
        const int32_t tape = (sum * (int32_t)(s->out_level >> 3)) >> 12; /* x the output level (Q15): 31 bits at most */
        const int32_t mix_l = (l >> 16) + tape, mix_r = (r >> 16) + tape;
        out_left[i] = (q31)sat16(mix_l) << 16;
        out_right[i] = (q31)sat16(mix_r) << 16;
        /* move the head */
        const int32_t acc = (int32_t)s->frac + velocity;
        int32_t to = (int32_t)s->pos + (acc >> 16);
        s->frac = (uint32_t)acc & 0xFFFFu;
        if (to < 0) {
            to = 0;
            s->frac = 0;
        } else if ((uint32_t)to >= s->len - 1u) {
            to = (int32_t)s->len - 1;
            s->frac = 0;
            s->transport = STOPPED; /* the tape's end */
        }
        /* recording: the input at every whole sample the head crossed, added to what is there */
        if (s->transport == RECORDING && to != s->written) {
            const int32_t x = (((l >> 1) + (r >> 1)) >> 16) * (int32_t)s->rec_level >> 15;
            int32_t from = s->written < 0 ? to : s->written + (to > s->written ? 1 : -1);
            for (int n = 0; n < FILL_MAX; n++) {
                rec[from] = sat16(rec[from] + x);
                mark(s, s->track, (uint32_t)from);
                if ((uint32_t)from + 1u > s->end) {
                    s->end = (uint32_t)from + 1u;
                }
                if (from == to) {
                    break;
                }
                from += to > from ? 1 : -1;
            }
            s->written = to;
        }
        s->pos = (uint32_t)to;
    }
    s->push -= s->push >> FRICTION_SHIFT; /* friction, once a block */
    if (s->push > -64 && s->push < 64) {
        s->push = 0;
    }
}

/* ---- the screen (T9 makes it the full one: reels, takes, loop, bars) ---- */

/* The screen is off the audio path: compiled for size on the unit, where L1 code is full (E86). */
#if defined(__GNUC__) && !defined(__clang__)
#define COLD __attribute__((optimize("Os")))
#else
#define COLD
#endif

#define LANE_H 7
#define LANE_GAP 2
#define WINDOW_SECONDS 8 /* the lanes show 8 s of tape, the head in the middle */

static COLD void draw(const void *state, const struct jim_canvas *canvas)
{
    const tape_state *s = state;
    const jim_canvas *c = canvas;
    const jim_rect a = jim_ui_safe();
    const int x0 = a.x0 + 4, x1 = a.x1 - 4, mid = (x0 + x1) / 2, y0 = a.y0 + 4;
    const int32_t per_px = (int32_t)(WINDOW_SECONDS * JIM_SAMPLE_RATE) / (x1 - x0);
    const uint32_t block_len = s->len / MAP_BLOCKS ? s->len / MAP_BLOCKS : 1u;
    /* only this canvas's columns and lanes: on the unit the screen is drawn a tile at a time (E87) */
    const int cx0 = c->x0 > x0 ? c->x0 : x0, cx1 = c->x0 + c->width < x1 ? c->x0 + c->width : x1;
    for (uint32_t t = 0; t < TRACKS; t++) {
        const int y = y0 + (int)t * (LANE_H + LANE_GAP);
        if (y >= c->y0 + c->height || y + LANE_H <= c->y0) {
            continue;
        }
        jim_fill(c, x0, y + LANE_H / 2, x1, y + LANE_H / 2 + 1, JIM_UI_LINE); /* the lane */
        /* the map block under each column, stepped without a division a column (none in hardware) */
        int32_t at = (int32_t)s->pos + (cx0 - mid) * per_px;
        int32_t block = at >= 0 ? (int32_t)((uint32_t)at / block_len) : -1;
        int32_t into = at >= 0 ? (int32_t)((uint32_t)at % block_len) : 0;
        for (int x = cx0; x < cx1; x++, at += per_px) {
            if (at >= 0 && (uint32_t)at < s->len && block >= 0 && block < (int32_t)MAP_BLOCKS &&
                (s->map[t][block / 8] & (1u << (block % 8)))) {
                jim_fill(c, x, y + 1, x + 1, y + LANE_H - 1, t == s->track ? JIM_ORANGE : JIM_GREY);
            }
            into += per_px;
            while (into >= (int32_t)block_len) {
                into -= (int32_t)block_len;
                block++;
            }
            if (at < 0 && at + per_px >= 0) { /* crossing the tape's start */
                block = 0;
                into = at + per_px;
            }
        }
        if (t == s->track) {
            jim_fill(c, x0 - 4, y, x0 - 2, y + LANE_H, s->transport == RECORDING ? JIM_RED : JIM_ORANGE);
        }
    }
    const int lanes_end = y0 + (int)TRACKS * (LANE_H + LANE_GAP);
    jim_fill(c, mid, y0 - 2, mid + 1, lanes_end, s->transport == RECORDING ? JIM_RED : JIM_UI_TEXT); /* the head */
    /* the readout */
    char line[48], n[12];
    jim_str_copy(line, sizeof line, "t");
    jim_decimal(n, s->track + 1);
    jim_str_append(line, sizeof line, n);
    jim_str_append(line, sizeof line, s->transport == RECORDING ? "  rec" : s->transport == PLAYING ? "  play" : "  stop");
    jim_text(c, x0, lanes_end + 8, 2, line, s->transport == RECORDING ? JIM_RED : JIM_UI_TEXT);
    jim_ui_note("tape.track", n, x0, lanes_end + 8, 20, 14);
    jim_ui_note("tape.transport", s->transport == RECORDING ? "rec" : s->transport == PLAYING ? "play" : "stop", x0,
                lanes_end + 8, 60, 14);
    const uint32_t seconds = s->pos / JIM_SAMPLE_RATE, tenths = (s->pos % JIM_SAMPLE_RATE) * 10u / JIM_SAMPLE_RATE;
    jim_decimal(line, (int32_t)seconds);
    jim_str_append(line, sizeof line, ".");
    jim_decimal(n, (int32_t)tenths);
    jim_str_append(line, sizeof line, n);
    jim_str_append(line, sizeof line, " s");
    jim_text(c, x1 - jim_text_width(2, line), lanes_end + 8, 2, line, JIM_UI_DIM);
    jim_ui_note("tape.time", line, x1 - jim_text_width(2, line), lanes_end + 8, jim_text_width(2, line), 14);
}

/* The screen moves by itself while the tape does (the head, the time, the lanes). */
static int animating(const void *state)
{
    const tape_state *s = state;
    return s->transport != STOPPED || s->push != 0;
}

const jim_module jim_engine_tape = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_TAPE,
    .id = "org.jimos.tape",
    .name = "tape",
    .state_size = sizeof(tape_state),
    .state_align = _Alignof(tape_state),
    .bulk_size = 40u * 1024u * 1024u, /* eight tracks: about a minute (tape.md) */
    .keys = JIM_MKEY_BIT(JIM_MKEY_REC) | JIM_MKEY_BIT(JIM_MKEY_PLAY) | JIM_MKEY_BIT(JIM_MKEY_STOP) |
            JIM_MKEY_BIT(JIM_MKEY_LEFT) | JIM_MKEY_BIT(JIM_MKEY_RIGHT) |
            JIM_MKEY_BIT(JIM_MKEY_T1) | JIM_MKEY_BIT(JIM_MKEY_T2) | JIM_MKEY_BIT(JIM_MKEY_T3) |
            JIM_MKEY_BIT(JIM_MKEY_T4),
    .endless = 1u << P_SCRUB,
    .params = {
        { "scrub", 0 },
        { "loop end", 0 },
        { "speed", 16384 },
        { "rec level", 16384 },
    },
    .help = { "blue: scrub, push the tape", "white: speed", "orange: record level", "rec + play: record" },
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .draw = draw,
    .animating = animating,
};
