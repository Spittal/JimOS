/*
 * Sink's screen: a faucet over a sink, line art on black (docs/drawing.md). The porcelain and the tap's pipe are a quiet
 * grey-blue; each part an encoder changes is in that encoder's colour:
 *   blue    sync: the stream of water. Its edges ripple with the sound's own wave: down each length of the stream that
 *           stands for one master cycle, the slave's wave runs as many cycles as the sync's ratio and is cut off where
 *           the next master cycle restarts it (the tear), exactly as the sound does
 *   green   shape: the tap's handle, turned from one side (saw) to the other (triangle)
 *   white   bright: rings on the water where the stream lands, and a splash while it sounds
 *   orange  sweep: a swirl in the basin, as long as the sweep is deep
 * Motion follows what is heard (sink.c: follow_sound, idle): the stream thickens and falls as it gets louder, the rings
 * spread, the swirl turns; silent, the water stands still, a thin line showing the wave.
 *
 * The stream's ripples are piecewise straight (the wave is: a saw, a triangle or a line between), so they are drawn
 * exactly, a point at each corner, the points fixed to the wave and falling with it: nothing shimmers (style 9).
 */
#include "screen.h"

#include "jim/dsp/osc_sine.h"
#include "jim/gfx.h"
#include "jim/path.h"

#define P(v) ((int)((v) * JIM_SUB))
#define ART_ROWS SINK_ART_ROWS

#define PORCELAIN JIM_RGB(0xa8, 0xb4, 0xc4)
#define BLUE JIM_RGB(0x5b, 0x8d, 0xff)
#define GREEN JIM_RGB(0x1f, 0xe3, 0x9a)
#define WHITE JIM_RGB(0xee, 0xee, 0xee)
#define ORANGE JIM_RGB(0xff, 0xa6, 0x00)

#define FINE 18 /* 1.1 px */
#define LINE 22 /* 1.4 px */
#define RIM 30  /* 1.9 px */

/* The scene, in pixels. */
#define STREAM_X 160
#define STREAM_TOP 50  /* the spout's mouth */
#define STREAM_END 111 /* where it meets the water */
#define PERIOD 30      /* a master cycle's length down the stream (sink.c's FALL_PERIOD) */
#define POOL_X 160
#define POOL_Y 113
#define NECK_X 195     /* the gooseneck's centre; the pillar stands under its right end */
#define NECK_Y 44
#define NECK_R 35

static int16_t words[2048]; /* off the stack (docs/drawing.md, speed 8): one path at a time */
static jim_path path;

static int sin_of(uint32_t turn)
{
    return jim_sine_table[turn >> JIM_SINE_INDEX_SHIFT];
}

static int cos_of(uint32_t turn)
{
    return sin_of(turn + 0x40000000u);
}

static void begin(void)
{
    jim_path_begin(&path, words, (int)(sizeof words / sizeof words[0]));
}

static void stroke(const jim_canvas *c, jim_rgb565 colour, int width, int alpha)
{
    jim_style s = JIM_STYLE(colour);
    s.width = width;
    s.alpha = alpha > 256 ? 256 : alpha;
    s.join = JIM_JOIN_ROUND;
    s.cap = JIM_CAP_ROUND;
    jim_stroke(c, &path, &s);
}

/* An ellipse's arc (JIM_SUB units), from turn a0 over `span`, as n segments; closed if it is the whole. */
static void ellipse(int cx, int cy, int rx, int ry, uint32_t a0, uint32_t span, int n, int closed)
{
    for (int k = 0; k <= n; k++) {
        const uint32_t a = a0 + (span / (uint32_t)n) * (uint32_t)k;
        const int x = cx + ((rx * cos_of(a)) >> 15), y = cy + ((ry * sin_of(a)) >> 15);
        if (k == 0) {
            jim_move(&path, x, y);
        } else {
            jim_line_to(&path, x, y);
        }
    }
    if (closed) {
        jim_close(&path);
    }
}

uint32_t sink_ratio_q16(int32_t offset)
{
    offset = offset < 0 ? 0 : offset > 60 * 256 ? 60 * 256 : offset;
    const int32_t e = offset / 3072, f = ((offset - e * 3072) * 256) / 3072; /* octaves, and a fraction Q8 */
    const uint32_t frac = 256u + (uint32_t)((f * (168 + ((f * 88) >> 8))) >> 8); /* 2^f within 0.3 %, Q8 */
    return (frac << 8) << e;
}

/* The wave at phase u (Q16 of a cycle, 0..65536), -4096..4096: saw rising, triangle falling then rising, a line
 * between (sink.c's wave()). */
static int wave_at(int32_t u, int shape)
{
    const int saw = -4096 + (int)((u * 8192) >> 16);
    const int tri = u < 32768 ? 4096 - (int)((u * 16384) >> 16) : -12288 + (int)((u * 16384) >> 16);
    return saw + (((tri - saw) * shape) >> 15);
}

/* The stream's points down one edge, in its own coordinate q (Q16 master periods from the spout), clipped to the
 * stream's length; `side` -1 left, 1 right. The pen moves to the first. */
typedef struct stream_pen {
    int first;
    int32_t last_q;
    int last_w;
    int32_t top_q, end_q;    /* the visible stretch */
    int half, amp, side;     /* half the width, the ripple's reach (JIM_SUB) */
} stream_pen;

static void stream_point_at(stream_pen *s, int32_t q, int w)
{
    const int32_t y = P(STREAM_TOP) + ((q * P(PERIOD)) >> 16);
    /* the water leaves the spout smooth: the ripples grow over the first 10 pixels */
    int32_t grow = (y - P(STREAM_TOP)) * 4096 / P(10);
    grow = grow > 4096 ? 4096 : grow < 0 ? 0 : grow;
    const int x = P(STREAM_X) + s->side * s->half + (int)((((w * s->amp) >> 12) * grow) >> 12);
    if (s->first) {
        jim_move(&path, x, (int)y);
        s->first = 0;
    } else {
        jim_line_to(&path, x, (int)y);
    }
}

/* A corner of the wave at q: the part of the segment from the last corner that is on the stream is drawn. */
static void stream_corner(stream_pen *s, int32_t q, int w)
{
    const int32_t q0 = s->last_q;
    const int w0 = s->last_w;
    s->last_q = q;
    s->last_w = w;
    if (q < s->top_q || q0 > s->end_q || q0 == INT32_MIN) {
        return;
    }
    if (q0 < s->top_q && q > q0) { /* enters at the spout */
        stream_point_at(s, s->top_q, w0 + (int)(((int32_t)(w - w0) * ((s->top_q - q0) >> 4)) / ((q - q0) >> 4 ? (q - q0) >> 4 : 1)));
    }
    if (q > s->end_q) { /* leaves at the water */
        if (q > q0) {
            stream_point_at(s, s->end_q, w0 + (int)(((int32_t)(w - w0) * ((s->end_q - q0) >> 4)) / ((q - q0) >> 4 ? (q - q0) >> 4 : 1)));
        }
        return;
    }
    stream_point_at(s, q, w);
}

/* One edge of the stream: master cycle after master cycle, each the slave's wave over `ratio` (Q16) of its cycles. */
static void stream_edge(stream_pen *s, uint32_t ratio, int shape, int32_t scroll)
{
    s->first = 1;
    s->last_q = INT32_MIN;
    s->last_w = 0;
    const int32_t start = -(scroll & 0xFFFF); /* the master cycle that began above the spout */
    const int32_t cycle_len = (int32_t)((0x80000000u / (ratio < 65536u ? 65536u : ratio > (16u << 16) ? 16u << 16 : ratio)) << 1);
    /* a slave cycle, Q16 periods (at most 16 a master cycle drawn: closer, they crowd) */
    for (int32_t m = start; m < s->end_q; m += 65536) {
        for (int32_t i = 0;; i++) {
            const int32_t at = i * cycle_len;
            if (at >= 65536) {
                break;
            }
            stream_corner(s, m + at, wave_at(0, shape));
            const int32_t mid = at + cycle_len / 2;
            if (mid >= 65536) { /* cut off before its middle */
                const int32_t u = (int32_t)(((uint32_t)(65536 - at) * 32768u / (uint32_t)cycle_len) << 1);
                stream_corner(s, m + 65536, wave_at(u, shape));
                break;
            }
            stream_corner(s, m + mid, wave_at(32768, shape));
            const int32_t end = at + cycle_len;
            if (end >= 65536) {
                const int32_t u = 32768 + (int32_t)(((uint32_t)(65536 - mid) * 32768u / (uint32_t)cycle_len) << 1);
                stream_corner(s, m + 65536, wave_at(u > 65535 ? 65535 : u, shape));
                break;
            }
            stream_corner(s, m + end, wave_at(65535, shape));
        }
    }
}

static uint32_t hash(uint32_t x)
{
    x *= 0x9E3779B1u;
    x ^= x >> 15;
    x *= 0x85EBCA77u;
    x ^= x >> 13;
    return x;
}

static void counter_and_basin(const jim_canvas *c)
{
    begin(); /* the counter's back and front edges */
    jim_move(&path, P(12), P(78)); /* behind the pillar: not through it */
    jim_line_to(&path, P(NECK_X + NECK_R - 7), P(78));
    jim_move(&path, P(NECK_X + NECK_R + 7), P(78));
    jim_line_to(&path, P(308), P(78));
    jim_move(&path, P(4), P(133));
    jim_line_to(&path, P(316), P(133));
    stroke(c, PORCELAIN, FINE, 150);
    begin(); /* the basin's rim */
    ellipse(P(POOL_X), P(106), P(120), P(25), 0, 0xFFFFFFFFu, 44, 1);
    stroke(c, PORCELAIN, RIM, 256);
    begin(); /* inside the rim, and the bowl's far wall going down to the water */
    ellipse(P(POOL_X), P(107), P(108), P(20), 0, 0xFFFFFFFFu, 40, 1);
    stroke(c, PORCELAIN, FINE, 200);
    begin(); /* the water's edge */
    ellipse(P(POOL_X), P(POOL_Y), P(74), P(12), 0, 0xFFFFFFFFu, 32, 1);
    stroke(c, PORCELAIN, FINE, 110);
}

/* The faucet: a pillar on the counter behind the basin, a gooseneck over to the spout above the water. */
static void faucet(const jim_canvas *c)
{
    begin();
    /* the gooseneck, two arcs over the top (a half turn from the right, anticlockwise on screen: up and over) */
    ellipse(P(NECK_X), P(NECK_Y), P(NECK_R + 4), P(NECK_R + 4), 0x80000000u, 0x80000000u, 20, 0);
    ellipse(P(NECK_X), P(NECK_Y), P(NECK_R - 4), P(NECK_R - 4), 0x80000000u, 0x80000000u, 16, 0);
    /* the pillar down to the counter, the spout's short drop */
    const int right = NECK_X + NECK_R;
    jim_move(&path, P(right + 4), P(NECK_Y));
    jim_line_to(&path, P(right + 4), P(90));
    jim_move(&path, P(right - 4), P(NECK_Y));
    jim_line_to(&path, P(right - 4), P(90));
    const int left = NECK_X - NECK_R;
    jim_move(&path, P(left - 4), P(NECK_Y));
    jim_line_to(&path, P(left - 4), P(STREAM_TOP));
    jim_move(&path, P(left + 4), P(NECK_Y));
    jim_line_to(&path, P(left + 4), P(STREAM_TOP));
    stroke(c, PORCELAIN, LINE, 256);
    begin(); /* the base and the spout's mouth */
    ellipse(P(right), P(90), P(9), P(2.5), 0, 0xFFFFFFFFu, 16, 1);
    ellipse(P(left), P(STREAM_TOP), P(4), P(1.2), 0, 0xFFFFFFFFu, 12, 1);
    stroke(c, PORCELAIN, FINE, 220);
}

/* The handle (green): a lever on the pillar, from up and to the right (saw) round to down and to the right
 * (triangle). */
static void handle(const jim_canvas *c, int shape)
{
    const int px = NECK_X + NECK_R + 4, py = 66;
    const uint32_t angle = 0xD5555555u + (uint32_t)shape * 0xAAAAu; /* -60 to +60 degrees */
    const int ex = P(px) + ((P(22) * cos_of(angle)) >> 15), ey = P(py) + ((P(22) * sin_of(angle)) >> 15);
    begin();
    jim_move(&path, P(px), P(py));
    jim_line_to(&path, ex, ey);
    stroke(c, GREEN, RIM, 256);
    begin();
    ellipse(ex, ey, P(3), P(3), 0, 0xFFFFFFFFu, 12, 1);
    ellipse(P(px), P(py), P(3.5), P(3.5), 0, 0xFFFFFFFFu, 12, 1);
    stroke(c, GREEN, LINE, 256);
}

/* The swirl (orange): two arms turning round where the water lands, longer as the sweep deepens. */
static void swirl(const jim_canvas *c, const sink_picture *p)
{
    if (p->sweep < 400) {
        return;
    }
    const int fade = p->sweep >= 6554 ? 230 : (p->sweep * 230) / 6554; /* fades in over the first fifth */
    const int reach = P(14) + ((P(52) * p->sweep) >> 15);
    begin();
    for (int arm = 0; arm < 2; arm++) {
        const uint32_t a0 = p->swirl + (uint32_t)arm * 0x80000000u;
        for (int k = 0; k <= 14; k++) {
            const int r = P(6) + (((reach - P(6)) * k) / 14);
            const uint32_t a = a0 + (uint32_t)k * 0x06000000u; /* three quarters of a turn along an arm */
            const int x = P(POOL_X) + ((r * cos_of(a)) >> 15), y = P(POOL_Y) + (((r * sin_of(a)) >> 15) * 11) / 64;
            if (k == 0) {
                jim_move(&path, x, y);
            } else {
                jim_line_to(&path, x, y);
            }
        }
    }
    stroke(c, ORANGE, LINE, fade);
}

/* The rings (white): spreading from where the stream lands, stronger with the brightness; they spread only while it
 * sounds, born small and fading as they reach the basin's edge. */
static void rings(const jim_canvas *c, const sink_picture *p)
{
    const int strength = 40 + ((p->bright * 200) >> 15);
    const uint32_t phase = p->scroll * 3u / 4u; /* the fall's clock: they spread with it */
    for (int k = 0; k < 3; k++) {
        const int32_t t = (int32_t)(((uint32_t)k * 21845u + (phase & 0xFFFFu)) % 65536u); /* 0..1, Q16 */
        const int rx = P(8) + ((P(62) * t) >> 16), ry = P(1.4) + ((P(9.6) * t) >> 16);
        const int born = t < 8192 ? t >> 5 : 256, dying = (65536 - t) >> 8;
        const int alpha = (strength * (born < dying ? born : dying)) >> 8;
        if (alpha < 8) {
            continue;
        }
        begin();
        ellipse(P(POOL_X), P(POOL_Y), rx, ry, 0, 0xFFFFFFFFu, 24, 1);
        stroke(c, WHITE, FINE, alpha);
    }
}

/* The splash (white): drops thrown up where the stream lands, while it sounds; more of them, and higher, as the sound
 * is brighter and louder. Each flies a parabola in its own time (the clock heard), so they move with time, not frames. */
static void splash(const jim_canvas *c, const sink_picture *p)
{
    const int drops = 2 + ((p->bright * 8 + 16384) >> 15);
    if (!drops || p->loud < 8) {
        return;
    }
    begin();
    for (int k = 0; k < drops; k++) {
        const uint32_t r = hash(0x51ABu + (uint32_t)k * 7919u);
        const uint32_t period = 9000u + (r & 8191u); /* frames a flight: about 0.2 to 0.4 s */
        const uint32_t t = (p->clock + (r >> 13)) % period;
        const int f = (int)((t << 12) / period); /* 0..4096 through the flight */
        const int side = (int)((r >> 7) & 63u) - 32;  /* across, -32..31 */
        const int high = P(5) + (((P(14) * p->loud) >> 8) * (int)((r >> 20) & 255u)) / 255;
        const int x = P(STREAM_X) + (((side * P(1)) * f) >> 12) * 3 / 4;
        const int y = P(STREAM_END) - ((high * 4 * f / 4096) * (4096 - f) >> 12);
        jim_move(&path, x - P(0.3), y);
        jim_line_to(&path, x + P(0.3), y);
    }
    stroke(c, WHITE, P(2), 240);
}

/* The stream (blue): two edges rippling with the wave, thicker as it is louder; still and thin when silent. */
static void stream(const jim_canvas *c, const sink_picture *p)
{
    const uint32_t ratio = sink_ratio_q16(p->offset);
    stream_pen s = { .top_q = 0, .end_q = ((STREAM_END - STREAM_TOP) << 16) / PERIOD };
    s.half = P(1.2) + ((P(3) * p->loud) >> 8);
    s.amp = P(3.5) + ((P(2) * p->loud) >> 8);
    begin();
    for (s.side = -1; s.side <= 1; s.side += 2) {
        stream_edge(&s, ratio, p->shape, (int32_t)p->scroll);
    }
    stroke(c, BLUE, LINE, p->loud ? 256 : 200);
}

void sink_draw_picture(const sink_picture *p, const struct jim_canvas *canvas)
{
    if (canvas->y0 >= ART_ROWS) {
        return;
    }
    jim_canvas art = *canvas; /* the art owns rows 0-135; the bar is below */
    if (art.y0 + art.height > ART_ROWS) {
        art.height = ART_ROWS - art.y0;
    }
    const jim_canvas *c = &art;
    counter_and_basin(c);
    swirl(c, p);
    rings(c, p);
    faucet(c);
    handle(c, p->shape);
    stream(c, p);
    splash(c, p);
}
