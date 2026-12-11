/*
 * Fabric's screen: a Jacquard loom, seen from above at an angle (isometric, as Bricks and the stack page: jim/iso.h,
 * docs/drawing.md), weaving a cloth out of what is played. Blue threads (the warp) run from the beam at the back,
 * under the loom's head, to where the cloth begins; the head lifts some of them, row by row, as its punched cards say,
 * and a green shuttle carries the weft across under the lifted ones. The cloth moves on over the front beam, falls,
 * and folds itself onto a pile that never gets higher. Each part in its encoder's colour:
 *   blue    table: the pattern (which threads are lifted: the holes in the cards, the cloth's weave), and how the
 *           threads lie on their way in (straight, twisted, in bands, braided)
 *   green   position: the weft; it moves the pattern along, so the same table weaves a different cloth
 *   white   tightness: the loom's frame, brighter as it tightens; slack, the threads are few and sag, taut they are
 *           many and straight
 *   orange  spread: a second ply beside each blue thread (width moves it further off)
 * Motion follows what is heard (fabric.c, follow_sound): the loom weaves only while it sounds, faster as it is louder,
 * and each row of the cloth is as bright as it was loud when woven, in the pattern of that moment: the cloth is a record
 * of the playing. The threads on their way in vibrate, each with its own harmonic of the frame being played. Silent,
 * everything stands still.
 *
 * World coordinates in JIM_SUB units from the back beam's far end on the floor: x along the threads (down to the
 * right), y across them (down to the left), z up.
 */
#include "screen.h"

#include "jim/dsp/osc_sine.h"
#include "jim/gfx.h"
#include "jim/iso.h"
#include "jim/path.h"
#include "wavetable.h"

#define PX(v) ((v) * JIM_SUB)
#define ART_ROWS 136

#define BLUE JIM_RGB(0x5b, 0x8d, 0xff)
#define GREEN JIM_RGB(0x1f, 0xe3, 0x9a)
#define WHITE JIM_RGB(0xee, 0xee, 0xee)
#define ORANGE JIM_RGB(0xff, 0xa6, 0x00)

#define FINE 18
#define LINE 22

/* The loom, pixels. */
#define ACROSS 64  /* the warp's width */
#define HIGH 24    /* the threads' height off the floor */
#define FELL 50    /* where the cloth begins */
#define FRONT 94   /* the front beam, 6 long; the cloth falls just past it */
#define FALL (FRONT + 7)
#define HEAD 24    /* the loom's head, over the threads */
#define HEAD_Z (HIGH + 14)
#define PILE 16    /* the pile's length */
#define FOLD 3     /* a fold's thickness */
#define FOLDS 4    /* the pile's height in folds */
#define FOLD_ROWS 8 /* rows of cloth to a fold */
#define WARP_POINTS 5
#define MAX_WARP 12

static int16_t words[1024]; /* one path at a time, off the stack (docs/drawing.md, speed 8) */
static jim_iso s = { .words = words, .max = (int)(sizeof words / sizeof words[0]) };

static int sin_of(uint32_t turn)
{
    return jim_sine_table[turn >> JIM_SINE_INDEX_SHIFT];
}

/* How far a thread swings, JIM_SUB: its harmonic's level (times h, so a saw's all swing alike and a square's evens
 * rest), as loud as what is heard, at most 3 px. */
static int swing(const fabric_picture *p, int h)
{
    const int f = (int)((p->frame_q16 + 32768u) >> 16);
    int32_t a = fabric_harmonic(p->table, f > FABRIC_FRAMES - 1 ? FABRIC_FRAMES - 1 : f, h) * h;
    a = a > 32767 ? 32767 : a;
    return (int)((((PX(3) * a) >> 15) * p->loud) >> 8);
}

/* Which passes over at a crossing: the table's pattern. 1: the weft over warp thread i in row j. */
static int weft_over(int table, int i, int j)
{
    switch (table) {
    case 1: return ((i + j) % 3) == 0;
    case 2: return ((i >> 1) + j) & 1;
    case 3: return ((i / 3) + (j >> 1)) & 1;
    case 4: return (i + (j >> 1)) & 1;
    default: return (i + j) & 1;
    }
}

typedef struct loom {
    int n;          /* warp threads */
    int sag;        /* how far the slack warp hangs, JIM_SUB */
    int glow, line; /* the frame's light and its lines' strength */
    uint32_t row;   /* the row being woven */
    int through;    /* how far through it, 0..63 (JIM_SUB of cloth) */
    int open;       /* the shed: how far the lifted threads are lifted now, Q15 */
} loom;

static loom w; /* off the stack */

/* Whether row r lifts warp thread i (the weft passes under it): as that row was woven, or will be. */
static int lifted(const fabric_picture *p, uint32_t r, int i)
{
    const int pattern = p->row_pattern ? p->row_pattern[r % FABRIC_ROWS] : 0;
    const int table = r == w.row ? p->table : pattern & 7;
    return !weft_over(table < FABRIC_TABLES ? table : 0, i, (int)(r & 31u) + (pattern >> 3));
}

/* Thread i's place across (JIM_SUB): evenly, but the bands' in threes. */
static int thread_across(const fabric_picture *p, int i)
{
    if (p->table == 3) {
        const int slot = (i / 3) * 4 + i % 3, total = (w.n * 4 + 2) / 3;
        return ((2 * slot + 1) * PX(ACROSS)) / (2 * total);
    }
    return ((2 * i + 1) * PX(ACROSS)) / (2 * w.n);
}

/* Point k of warp thread i on its way in (`ply`: moved across that far), on the screen: where the table lays it, as
 * high as the head lifts it, swinging. */
static jim_iso_pt warp_point(const fabric_picture *p, int i, int k, int ply, int amp, uint32_t now)
{
    const int along = (k * FELL) / (WARP_POINTS - 1);
    const int bow = sin_of((uint32_t)k * (0x80000000u / (WARP_POINTS - 1))); /* none at either end */
    int y = thread_across(p, i) + ply;
    if (p->table == 1) { /* twist: each leans in a wave, out of step with the next */
        y += (((PX(4) * sin_of((uint32_t)along * 155000000u + (uint32_t)i * 478544000u)) >> 15) * bow) >> 15;
    } else if (p->table == 4) { /* braid: neighbours swing opposite ways */
        y += (((i & 1 ? PX(5) : -PX(5)) * sin_of((uint32_t)along * 206000000u)) >> 15) * bow >> 15;
    }
    const int shed = along <= HEAD ? (along * 4096) / HEAD : ((FELL - along) * 4096) / (FELL - HEAD);
    const int lift = ((lifted(p, w.row, i) ? PX(5) : -PX(3)) * w.open) >> 15;
    int z = PX(HIGH) + PX(1) + ((lift * shed) >> 12) - ((w.sag * bow) >> 15);
    if (amp) {
        z += (((amp * sin_of((uint32_t)(k * (1 + i % 3)) * (0x80000000u / (WARP_POINTS - 1)))) >> 15) * sin_of(now)) >> 15;
    }
    return jim_iso_at(&s, PX(along), y, z);
}

static void warp(const fabric_picture *p, int ply, int width, jim_rgb565 colour, int alpha)
{
    const uint32_t rate = 97391u; /* 1 Hz a frame of the clock: 2^32 / 44100 */
    jim_iso_begin(&s);
    for (int i = 0; i < w.n; i++) {
        const int amp = swing(p, 1 + i);
        const uint32_t now = p->clock * (rate * (uint32_t)(5 + (i % 5) * 2) / 2u) + (uint32_t)i * 0x2F000000u;
        for (int k = 0; k < WARP_POINTS; k++) {
            const jim_iso_pt at = warp_point(p, i, k, ply, amp, now);
            if (k == 0) {
                jim_iso_move(&s, at);
            } else {
                jim_iso_line(&s, at);
            }
        }
        if (!ply) { /* on through the cloth, to where it falls */
            jim_iso_line(&s, jim_iso_at(&s, PX(FALL), thread_across(p, i), PX(HIGH) + PX(1)));
        }
    }
    jim_iso_stroke(&s, width, colour, alpha);
}

static void part(const jim_iso_box *b)
{
    jim_iso_draw_box(&s, b, WHITE, w.glow, LINE, w.line);
}

/* A point of the cloth `far` (JIM_SUB) from where it was woven, `across` over: along the loom, then down the fall. */
static jim_iso_pt cloth_at(int far, int across)
{
    const int flat = PX(FALL - FELL);
    if (far <= flat) {
        return jim_iso_at(&s, PX(FELL) + far, across, PX(HIGH) + PX(1));
    }
    return jim_iso_at(&s, PX(FALL), across, PX(HIGH) + PX(1) - (far - flat));
}

/* The cloth (blue and green): from where it is woven to the front beam and down to the pile, each row a green line
 * broken where the blue thread passes over it, as bright as it was loud. */
static void cloth(void)
{
    const int top = PX(HIGH) + PX(1), low = PX(FOLDS * FOLD);
    const jim_iso_pt a = jim_iso_at(&s, PX(FELL), 0, top), b = jim_iso_at(&s, PX(FALL), 0, top);
    const jim_iso_pt d = jim_iso_at(&s, PX(FALL), PX(ACROSS), top), e = jim_iso_at(&s, PX(FELL), PX(ACROSS), top);
    jim_iso_quad(&s, a, b, d, e, jim_iso_tint(BLUE, 56));
    jim_iso_quad(&s, b, d, jim_iso_at(&s, PX(FALL), PX(ACROSS), low), jim_iso_at(&s, PX(FALL), 0, low),
                 jim_iso_tint(BLUE, 30));
    jim_iso_begin(&s); /* its edges */
    jim_iso_move(&s, a);
    jim_iso_line(&s, b);
    jim_iso_line(&s, jim_iso_at(&s, PX(FALL), 0, low));
    jim_iso_move(&s, e);
    jim_iso_line(&s, d);
    jim_iso_line(&s, jim_iso_at(&s, PX(FALL), PX(ACROSS), low));
    jim_iso_move(&s, b);
    jim_iso_line(&s, d);
    jim_iso_stroke(&s, FINE, BLUE, 200);
}

static void rows(const fabric_picture *p)
{
    const int length = PX(FALL - FELL) + PX(HIGH + 1 - FOLDS * FOLD);
    const int half = PX(ACROSS) / (2 * w.n);
    for (int j = 0; w.through + j * PX(FABRIC_ROW) < length; j++) {
        const uint32_t r = w.row - (uint32_t)j;
        const int far = w.through + j * PX(FABRIC_ROW);
        const int loud = p->row_loud ? p->row_loud[r % FABRIC_ROWS] : 0;
        if (!loud) {
            continue; /* nothing woven there yet */
        }
        jim_iso_begin(&s);
        int open = 0;
        for (int i = 0; i <= w.n; i++) { /* a stretch for each run of threads it passes over */
            const int over = i < w.n && !lifted(p, r, i);
            if (over && !open) {
                jim_iso_move(&s, cloth_at(far, thread_across(p, i) - half));
            } else if (!over && open) {
                jim_iso_line(&s, cloth_at(far, thread_across(p, i - 1) + half));
            }
            open = over;
        }
        jim_iso_stroke(&s, LINE, GREEN, 96 + ((loud * 160) >> 8));
    }
}

/* The pile: the cloth folded back and forth onto itself. A fold is laid while FOLD_ROWS rows are woven, and the pile
 * sinks by a fold meanwhile, so it stays as high as it was. */
static void pile(void)
{
    const int cycle = PX(FOLD_ROWS * FABRIC_ROW);
    const uint32_t woven = w.row * (uint32_t)PX(FABRIC_ROW) + (uint32_t)w.through;
    const int f = (int)(woven % (uint32_t)cycle), back = (int)((woven / (uint32_t)cycle) & 1u);
    const int sunk = (PX(FOLD) * f) / cycle;
    for (int k = 0; k <= FOLDS; k++) {
        jim_iso_box fold = { PX(FALL), PX(2), k * PX(FOLD) - sunk, PX(PILE), PX(ACROSS - 4), PX(FOLD) };
        if (k == 0) { /* the lowest: into the floor */
            fold.z = 0;
            fold.h = PX(FOLD) - sunk;
        } else if (k == FOLDS) { /* the newest: laid out from one end, then the next from the other */
            fold.lx = (PX(PILE) * f) / cycle;
            fold.x = back ? PX(FALL + PILE) - fold.lx : PX(FALL);
        }
        if (fold.h < PX(1) / 2 || fold.lx < PX(1)) {
            continue;
        }
        jim_iso_draw_box(&s, &fold, BLUE, 84, FINE, 256);
        jim_iso_begin(&s); /* the weft along its near edge */
        jim_iso_move(&s, jim_iso_at(&s, fold.x, fold.y + fold.ly, fold.z + fold.h / 2));
        jim_iso_line(&s, jim_iso_at(&s, fold.x + fold.lx, fold.y + fold.ly, fold.z + fold.h / 2));
        jim_iso_stroke(&s, FINE, GREEN, 200);
    }
}

void fabric_draw_picture(const fabric_picture *p, const struct jim_canvas *canvas)
{
    if (canvas->y0 >= ART_ROWS) {
        return;
    }
    jim_canvas art = *canvas;
    if (art.y0 + art.height > ART_ROWS) {
        art.height = ART_ROWS - art.y0;
    }
    s.c = &art;
    s.ox = PX(140);
    s.oy = PX(43);
    w.n = 6 + ((p->tight * (MAX_WARP - 6)) >> 15);
    w.sag = ((32767 - p->tight) * PX(3)) >> 15;
    w.glow = 60 + ((p->tight * 130) >> 15);
    w.line = 140 + ((p->tight * 116) >> 15);
    w.row = p->woven >> FABRIC_ROW_SHIFT;
    w.through = (int)((p->woven >> 12) & (uint32_t)(PX(FABRIC_ROW) - 1));
    w.open = sin_of((uint32_t)w.through * (0x80000000u / (uint32_t)PX(FABRIC_ROW))); /* shut as a row is beaten in */
    const int width = LINE - (((LINE - FINE) * p->tight) >> 15); /* taut threads thinner */

    /* the frame's far parts: three legs, the back beam, the far rail and the head's far post */
    static const int16_t legs[4][2] = { { 0, -4 }, { FRONT + 2, -4 }, { 0, ACROSS }, { FRONT + 2, ACROSS } };
    for (int k = 0; k < 3; k++) {
        part(&(jim_iso_box){ PX(legs[k][0]), PX(legs[k][1]), 0, PX(4), PX(4), PX(HIGH - 4) });
    }
    part(&(jim_iso_box){ -PX(6), -PX(4), PX(HIGH - 6), PX(6), PX(ACROSS + 8), PX(7) });
    part(&(jim_iso_box){ 0, -PX(4), PX(HIGH - 4), PX(FRONT), PX(4), PX(4) });
    part(&(jim_iso_box){ PX(HEAD - 2), -PX(4), PX(HIGH), PX(4), PX(4), PX(HEAD_Z - HIGH) });

    /* the threads on their way in: the second ply (orange) beside each, then the warp (blue), and the cords that
     * lift them, down from the head */
    if (p->spread > 1638) {
        warp(p, PX(3) / 2 + ((PX(2) * p->width) >> 15), FINE, ORANGE, 64 + ((p->spread * 192) >> 15));
    }
    /* the front beam and the last leg, then the cloth over the beam */
    part(&(jim_iso_box){ PX(legs[3][0]), PX(legs[3][1]), 0, PX(4), PX(4), PX(HIGH - 4) });
    part(&(jim_iso_box){ PX(FRONT), -PX(4), PX(HIGH - 6), PX(6), PX(ACROSS + 8), PX(7) });
    cloth();
    warp(p, 0, width, BLUE, 256);
    rows(p);
    jim_iso_begin(&s);
    for (int i = 0; i < w.n; i++) {
        jim_iso_move(&s, jim_iso_at(&s, PX(HEAD), thread_across(p, i), PX(HEAD_Z)));
        jim_iso_line(&s, warp_point(p, i, (HEAD * (WARP_POINTS - 1)) / FELL, 0, 0, 0));
    }
    jim_iso_stroke(&s, 14, BLUE, 110);

    /* the shuttle (green), across and back a row each way, the weft behind it */
    const int went = (w.through * PX(ACROSS - 8)) / PX(FABRIC_ROW);
    const int at = PX(4) + (w.row & 1u ? PX(ACROSS - 8) - went : went);
    jim_iso_begin(&s);
    jim_iso_move(&s, jim_iso_at(&s, PX(FELL), w.row & 1u ? PX(ACROSS) : 0, PX(HIGH) + PX(1)));
    jim_iso_line(&s, jim_iso_at(&s, PX(FELL - 5), at, PX(HIGH) + PX(2)));
    jim_iso_stroke(&s, FINE, GREEN, 256);
    jim_iso_draw_box(&s, &(jim_iso_box){ PX(FELL - 7), at - PX(4), PX(HIGH) + PX(1), PX(4), PX(8), PX(2) }, GREEN, 170,
                     FINE, 256);

    /* the near rail; the head: its near post and the box across, the card on it */
    part(&(jim_iso_box){ 0, PX(ACROSS), PX(HIGH - 4), PX(FRONT), PX(4), PX(4) });
    part(&(jim_iso_box){ PX(HEAD - 2), PX(ACROSS), PX(HIGH), PX(4), PX(4), PX(HEAD_Z - HIGH) });
    part(&(jim_iso_box){ PX(HEAD - 6), -PX(4), PX(HEAD_Z), PX(12), PX(ACROSS + 8), PX(7) });
    jim_iso_begin(&s); /* the card: a hole for each thread this row lifts, and behind it the next row's */
    for (int row = 0; row < 2; row++) {
        for (int i = 0; i < w.n; i++) {
            const int hole = row ? !weft_over(p->table < FABRIC_TABLES ? p->table : 0, i, (int)((w.row + 1u) & 31u))
                                 : lifted(p, w.row, i);
            if (hole) {
                const jim_iso_pt dot = jim_iso_at(&s, PX(HEAD + 3 - 6 * row), thread_across(p, i), PX(HEAD_Z + 7));
                jim_move(&s.path, dot.x - 4, dot.y);
                jim_line_to(&s.path, dot.x + 4, dot.y);
            }
        }
    }
    jim_iso_stroke(&s, 30, BLUE, 256);

    pile();
}
