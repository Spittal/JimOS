/*
 * Belt's screen: a conveyor seen almost side on (the mockup, tools/mockups/engines.html; docs/drawing.md). A chute far
 * left drops packages, the grains, onto the belt; they ride it off the end. The sample's waveform lies inside the belt's
 * loop between its rollers, with the stretch being read. Each part in its encoder's colour (the engine's parameters,
 * the owner, 2026-12-07):
 *   blue    position: the read head on the waveform and the stretch it reads; shift: shape, the grain's window drawn
 *           over that stretch (a short burst, a smooth hump, a long one)
 *   green   size: the packages (bigger for longer grains; they drop as the grains start, so short grains a flood) and
 *           the read stretch's far end; shift: variation, the packages scattered and tumbling
 *   white   cutoff: the belt, and a curtain of flaps over its end that hangs lower as the cutoff closes
 *   orange  resonance: packages ring as they land, a flash and a bounce
 * The belt moves with what is heard (belt.c, follow_sound); silent, it stands still. Times come from the view's clock
 * (frames heard), never from frames drawn.
 */
#include "screen.h"

#include "jim/dsp/osc_sine.h"
#include "jim/gfx.h"
#include "jim/path.h"

#define PX(v) ((v) * JIM_SUB)
#define ART_ROWS 136

/* The OP-1's colours, bright tints for lines on black (docs/drawing.md, style 3); depth a faded tint of each. */
#define BLUE JIM_RGB(0x5b, 0x8d, 0xff)
#define GREEN JIM_RGB(0x1f, 0xe3, 0x9a)
#define WHITE JIM_RGB(0xee, 0xee, 0xee)
#define ORANGE JIM_RGB(0xff, 0xa6, 0x00)
#define FADED 96 /* 0.375 */

/* Widths, JIM_SUB units (docs/drawing.md, style 2). */
#define FINE 18 /* 1.1 px */
#define LINE 22 /* 1.4 px */
#define BOLD 30 /* 1.9 px */

/* The belt: its loop from L to R, its top at TOP, H high; rollers at each end. */
#define L 50
#define R 302
#define TOP 84
#define H 32
#define RAD (H / 2)
#define CY (TOP + RAD)
#define ROLLER 11 /* the rollers' inner circle */
#define TREADS 10 /* px between treads */
/* The waveform inside the loop: BELT_COLUMNS columns, 2 px apart, from WAVE_X; up to WAVE_H above and below CY. */
#define WAVE_X (L + 2 * RAD + 2)
#define WAVE_W (BELT_COLUMNS * 2)
#define WAVE_H 12
/* The chute, far left: its mouth, and where packages land. */
#define MOUTH_X 40
#define MOUTH_Y 50
#define LAND (L + 24)
/* The curtain over the belt's end. */
#define CURTAIN_X (R - 18)
#define CURTAIN_Y 56
#define FLAPS 5

/* Times, in the view's clock (frames). */
#define FALL (44100u * 3u / 10u) /* a package falls from the chute for 0.3 s */
#define RING (44100u * 7u / 20u) /* and rings for 0.35 s after it lands */
#define FLASH (44100u * 3u / 25u) /* its flash, 0.12 s */

static jim_rgb565 faded(jim_rgb565 colour)
{
    jim_rgb565 c = JIM_BLACK;
    jim_blend(&c, colour, FADED);
    return c;
}

static jim_style style(jim_rgb565 colour, int width, int alpha)
{
    jim_style s = JIM_STYLE(colour);
    s.width = width;
    s.alpha = alpha;
    return s;
}

static int sin_of(uint32_t turn)
{
    return jim_sine_table[turn >> JIM_SINE_INDEX_SHIFT];
}

static int cos_of(uint32_t turn)
{
    return sin_of(turn + 0x40000000u);
}

/* log2 of x in Q8, x >= 1. */
static int log2_q8(uint32_t x)
{
    int e = 0;
    while (x >> (e + 1)) {
        e++;
    }
    const uint32_t frac = e >= 8 ? (x >> (e - 8)) & 255u : (x << (8 - e)) & 255u;
    return (e << 8) + (int)frac;
}

/* The chute, far left: two walls curving to its mouth, a faded green (where the packages come from). */
static void draw_chute(const jim_canvas *c)
{
    jim_path p;
    jim_path_begin(&p, 0, 0);
    jim_move(&p, PX(18), 0);
    jim_line_to(&p, PX(18), PX(34));
    jim_curve_to(&p, PX(18), PX(48), PX(26), PX(56), PX(36), PX(56));
    jim_line_to(&p, PX(44), PX(44));
    jim_curve_to(&p, PX(38), PX(44), PX(34), PX(38), PX(34), PX(30));
    jim_line_to(&p, PX(34), 0);
    const jim_style s = style(faded(GREEN), LINE, 256);
    jim_stroke(c, &p, &s);
}

/* The belt (white): its far edge, the loop round the rollers, treads and spokes moving with it. */
static void draw_belt(const jim_canvas *c, int32_t travel)
{
    const jim_style edge = style(faded(WHITE), FINE, 256), loop = style(WHITE, LINE, 256);
    jim_path p;
    jim_path_begin(&p, 0, 0);
    jim_move(&p, PX(L + RAD + 4), PX(TOP - 3));
    jim_line_to(&p, PX(R - RAD + 4), PX(TOP - 3));
    /* the treads on top, moving right with the belt */
    const int off = (int)(((uint32_t)travel >> 4) % (uint32_t)PX(TREADS)); /* 1/256 px to JIM_SUB */
    for (int x = PX(L + RAD) + off; x < PX(R - RAD - 4); x += PX(TREADS)) {
        jim_move(&p, x, PX(TOP));
        jim_line_to(&p, x + PX(4), PX(TOP - 3));
    }
    jim_stroke(c, &p, &edge);
    jim_path_begin(&p, 0, 0);
    jim_move(&p, PX(L + RAD), PX(TOP));
    jim_line_to(&p, PX(R - RAD), PX(TOP));
    jim_arc(&p, PX(R - RAD), PX(CY), PX(RAD), -JIM_DEG(90), JIM_DEG(90));
    jim_line_to(&p, PX(L + RAD), PX(TOP + H));
    jim_arc(&p, PX(L + RAD), PX(CY), PX(RAD), JIM_DEG(90), JIM_DEG(270));
    jim_close(&p);
    jim_stroke(c, &p, &loop);
    /* the rollers: a circle and three spokes each, turning as far as the belt moves (2 pi ROLLER px a turn) */
    const uint32_t turn = (uint32_t)travel * 3884u; /* 2^32 / (256 x 2 pi 11) */
    jim_path_begin(&p, 0, 0);
    for (int r = 0; r < 2; r++) {
        const int cx = PX(r ? R - RAD : L + RAD);
        jim_circle(&p, cx, PX(CY), PX(ROLLER));
        for (int k = 0; k < 3; k++) {
            const uint32_t a = turn + (uint32_t)k * 0x55555555u;
            jim_move(&p, cx, PX(CY));
            jim_line_to(&p, cx + ((PX(ROLLER) * cos_of(a)) >> 15), PX(CY) + ((PX(ROLLER) * sin_of(a)) >> 15));
        }
    }
    const jim_style roller = style(WHITE, FINE, 220);
    jim_stroke(c, &p, &roller);
}

/* The sample inside the loop (blue, faded) and the stretch being read (blue): the head at the position, the far end
 * (green) a grain's size on, and over it the grain's window (blue, shape). */
static void draw_sample(const jim_canvas *c, const belt_picture *p)
{
    const belt_view *v = p->view;
    const int head = WAVE_X + ((p->position * WAVE_W) >> 15);
    int reach = p->length ? (int)((p->size * WAVE_W) / p->length) : WAVE_W / 8;
    reach = reach < 2 ? 2 : reach;
    const int end = head + reach > WAVE_X + WAVE_W ? WAVE_X + WAVE_W : head + reach;
    const jim_rgb565 dim = faded(BLUE);
    for (int col = 0; col < BELT_COLUMNS; col++) {
        const int x = WAVE_X + 2 * col;
        const int peak = v && p->length && v->overview_for == p->length ? v->overview[col] : 0;
        const int h = (peak * WAVE_H) >> 7;
        jim_fill(c, x, CY - h, x + 1, CY + h + 1, x >= head && x < end ? BLUE : dim);
    }
    jim_path path;
    const jim_style head_line = style(BLUE, LINE, 256), end_line = style(GREEN, FINE, 256);
    jim_path_begin(&path, 0, 0);
    jim_move(&path, PX(head) + 8, PX(TOP + 4));
    jim_line_to(&path, PX(head) + 8, PX(TOP + H - 4));
    jim_stroke(c, &path, &head_line);
    jim_path_begin(&path, 0, 0);
    jim_move(&path, PX(end) + 8, PX(TOP + 7));
    jim_line_to(&path, PX(end) + 8, PX(TOP + H - 7));
    jim_stroke(c, &path, &end_line);
    /* the window: a hump over the grain's reach (a tenth of its size, all of it, up to twice), sin^2 */
    const int span = (reach * (int)p->reach_q15) >> 15;
    if (span >= 2) {
        jim_path_begin(&path, 0, 0);
        enum { STEPS = 12 };
        for (int k = 0; k <= STEPS; k++) {
            const int s = sin_of((uint32_t)k * (0x80000000u / STEPS)); /* sin(pi k / STEPS) */
            const int x = PX(head) + 8 + (PX(span) * k) / STEPS, y = PX(CY) - ((PX(WAVE_H + 2) * ((s * s) >> 15)) >> 15);
            if (k == 0) {
                jim_move(&path, x, y);
            } else {
                jim_line_to(&path, x, y);
            }
        }
        const jim_style window = style(BLUE, FINE, 200);
        jim_stroke(c, &path, &window);
    }
}

/* One package (green): a box with its top and side showing, its middle at (x, y) (JIM_SUB), turned by `turn`, w by h
 * px; its face black, so the belt behind doesn't show through. */
static void draw_package(const jim_canvas *c, int x, int y, int w, int h, uint32_t turn, int alpha)
{
    const int dx = 3 * JIM_SUB / 2, dy = -JIM_SUB; /* the box's depth, up and right */
    const int bx = -PX(w) / 2, by = -PX(h) / 2, bw = PX(w), bh = PX(h);
    const int pts[7][2] = { { bx, by }, { bx + dx, by + dy }, { bx + bw + dx, by + dy }, { bx + bw + dx, by + bh + dy },
                            { bx + bw, by + bh }, { bx, by + bh }, { bx + bw, by } };
    const int cs = cos_of(turn), sn = sin_of(turn);
    int px[7], py[7];
    for (int k = 0; k < 7; k++) {
        px[k] = x + ((pts[k][0] * cs - pts[k][1] * sn) >> 15);
        py[k] = y + ((pts[k][0] * sn + pts[k][1] * cs) >> 15);
    }
    jim_path p;
    jim_path_begin(&p, 0, 0);
    jim_move(&p, px[0], py[0]);
    for (int k = 1; k < 6; k++) {
        jim_line_to(&p, px[k], py[k]);
    }
    jim_close(&p);
    jim_fill_path_solid(c, &p, JIM_BLACK);
    const jim_style outline = style(GREEN, LINE, alpha);
    jim_stroke(c, &p, &outline);
    jim_path_begin(&p, 0, 0); /* the front's top and right edges, and the top's near corner */
    jim_move(&p, px[0], py[0]);
    jim_line_to(&p, px[6], py[6]);
    jim_line_to(&p, px[4], py[4]);
    jim_move(&p, px[6], py[6]);
    jim_line_to(&p, px[2], py[2]);
    const jim_style edges = style(GREEN, FINE, alpha);
    jim_stroke(c, &p, &edges);
}

/* The packages: the last grains started, oldest first. Each falls from the chute, lands (an orange flash and a bounce
 * as loud as the resonance), rides the belt as far as it has moved since, and drops off the end. */
static void draw_packages(const jim_canvas *c, const belt_picture *p)
{
    const belt_view *v = p->view;
    if (!v || !v->made) {
        return;
    }
    const uint32_t count = v->made < BELT_DROPS ? v->made : BELT_DROPS;
    static int16_t flash_words[384]; /* its own words: the packages use the library's while it's being built */
    jim_path flashes;
    jim_path_begin(&flashes, flash_words, (int)(sizeof flash_words / sizeof flash_words[0]));
    int flashed = 0;
    int layer = 0, prev_w = 0;      /* piling: a package landing on the last one sits on top of it, up to 3 high */
    int32_t prev_travel = 0;
    for (uint32_t i = v->made - count; i != v->made; i++) {
        const belt_drop *d = &v->drops[i % BELT_DROPS];
        const uint32_t age = v->clock - d->born;
        /* its size from the grain's length: 5 ms to 1 s, on a log scale */
        int t = ((log2_q8(d->frames < 220u ? 220u : d->frames) - 1992) * 256) / 1958; /* 0..256 */
        t = t < 0 ? 0 : t > 256 ? 256 : t;
        const int w = 5 + ((9 * t) >> 8), h = 4 + ((6 * t) >> 8);
        const int apart = (d->travel - prev_travel) >> 8; /* px the belt moved between it and the last */
        layer = i != v->made - count && apart * 5 < (w + prev_w) * 2 ? (layer + 1) % 3 : 0;
        prev_travel = d->travel;
        prev_w = w;
        /* variation's push: where it lands, how it tumbles */
        const int land = PX(LAND) + ((d->scatter * PX(24)) >> 7);
        int x, y; /* its middle, JIM_SUB */
        uint32_t turn = 0;
        if (age < FALL) {
            const int f = (int)((age << 12) / FALL); /* 0..4096 */
            x = PX(MOUTH_X) + (((land - PX(MOUTH_X)) * f) >> 12);
            const int fall = PX(TOP) - PX(h) / 2 - (layer * PX(h) * 7) / 8 - PX(MOUTH_Y);
            y = PX(MOUTH_Y) + ((((fall * f) >> 12) * f) >> 12) - ((PX(6) * sin_of((uint32_t)f << 19)) >> 15);
            turn = (uint32_t)(d->scatter * f) << 11; /* up to about a quarter turn by the landing */
        } else {
            const uint32_t on = age - FALL;
            x = land + ((v->travel - d->travel) >> 4); /* the belt's travel since it dropped (1/256 px) */
            y = PX(TOP) - PX(h) / 2 - (layer * PX(h) * 7) / 8; /* on the belt, or on the pile */
            if (on < RING && p->resonance > 1638) { /* it rings: bounces, smaller and smaller */
                const int left = (int)(((RING - on) << 12) / RING); /* 4096 .. 0 */
                const int amp = (((PX(10) * p->resonance) >> 15) * ((left * left) >> 12)) >> 12;
                const int s = sin_of((uint32_t)on * 438231u); /* 4.5 bounces a second */
                y -= (amp * (s < 0 ? -s : s)) >> 15;
            }
            if (on < FLASH && p->resonance > 1638 && flashed < 8) { /* a flash where it hits */
                const int len = PX(3) + ((PX(6) * p->resonance) >> 15);
                const int grow = (len * (int)((FLASH - on) * 256u / FLASH)) >> 8;
                static const int rays[4][2] = { { -27000, -15000 }, { -14000, -27000 }, { 14000, -27000 },
                                                { 27000, -15000 } };
                for (int r = 0; r < 4; r++) {
                    jim_move(&flashes, x + ((rays[r][0] * PX(w / 2 + 1)) >> 15), PX(TOP) + ((rays[r][1] * PX(1)) >> 15));
                    jim_line_to(&flashes, x + ((rays[r][0] * (PX(w / 2 + 1) + grow)) >> 15),
                                PX(TOP) + ((rays[r][1] * (PX(1) + grow)) >> 15));
                }
                flashed++;
            }
            if (x > PX(R - 2)) { /* off the end: it tips over and falls */
                const int over = (x - PX(R - 2)) >> 4; /* px past the end */
                y += (over * over * 256) / 324;      /* (px / 18)^2 x 16 px */
                turn = (uint32_t)over << 25;          /* a 128th of a turn a px */
            }
        }
        if (y - PX(h) > PX(ART_ROWS) || x > PX(330)) {
            continue; /* gone */
        }
        draw_package(c, x, y, w, h, turn, 256);
    }
    if (flashed) {
        const jim_style flash = style(ORANGE, FINE, 256);
        jim_stroke(c, &flashes, &flash);
    }
}

/* The curtain over the belt's end (white): a bar, and flaps hanging from it as the cutoff closes; open, they fade out. */
static void draw_curtain(const jim_canvas *c, q15 cutoff)
{
    jim_path p;
    jim_path_begin(&p, 0, 0);
    jim_move(&p, PX(CURTAIN_X - 4), PX(CURTAIN_Y));
    jim_line_to(&p, PX(R + 8), PX(CURTAIN_Y));
    const jim_style bar = style(faded(WHITE), LINE, 256);
    jim_stroke(c, &p, &bar);
    const int length = ((Q15_MAX - cutoff) * PX(TOP - 2 - CURTAIN_Y)) >> 15; /* down to just above the belt */
    if (length < JIM_SUB / 2) {
        return;
    }
    jim_path_begin(&p, 0, 0);
    for (int k = 0; k < FLAPS; k++) {
        const int x = PX(CURTAIN_X + 1 + 5 * k);
        jim_move(&p, x, PX(CURTAIN_Y));
        jim_line_to(&p, x, PX(CURTAIN_Y) + length);
    }
    const int alpha = length >= PX(4) ? 256 : (length * 256) / PX(4); /* fades in over its first 4 px */
    const jim_style flaps = style(WHITE, LINE, alpha);
    jim_stroke(c, &p, &flaps);
}

void belt_draw_picture(const belt_picture *p, const struct jim_canvas *canvas)
{
    if (canvas->y0 >= ART_ROWS) {
        return;
    }
    jim_canvas art = *canvas; /* the art owns rows 0-135; the bar is below */
    if (art.y0 + art.height > ART_ROWS) {
        art.height = ART_ROWS - art.y0;
    }
    const jim_canvas *c = &art;
    draw_chute(c);
    draw_belt(c, p->view ? p->view->travel : 0);
    draw_sample(c, p);
    draw_packages(c, p);
    draw_curtain(c, p->cutoff);
}
