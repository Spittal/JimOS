/*
 * Stack: what JimOS is and what is installed on it, a utility (ABI 7 amendment; the owner's design, 2026-12-07, from
 * the mockup tools/mockups/stack.html).
 *
 * It opens on the project's three principles, front and centre. Blue's first detent scrolls them away to the JimOS
 * foundation, a gridded plate in perspective; each detent after drops the next installed module onto it as a tower of
 * blocks (a field of towers, after the PS2's memory-card screen), the kinds in clusters in the owner's order (synths,
 * drums, the multitrack, the mixer, the recorder, sequencers, effects, modulators, inputs, the clock, utilities), and
 * turns the field about 15 degrees. A tower's height is the memory its module asks for (state_size), a block a
 * doubling from 64 bytes. Past the last tower blue only spins the field, for as long as it turns; turned back from
 * there, the first detent takes the last tower off. On the right, what the field holds, scrolling with it.
 *
 * Orange turns to a second page (E271), a list as every list (orange scrolls it): each installed module and how it
 * runs: "privileged" (its manifest declares it: outside isolation), or for an isolated module what it declares that
 * keeps or changes something on the unit ("storage", "screen-set"), or "isolated" when it declares neither. Orange
 * turned back past the first row is the field again. Read from the system service. Nothing is granted on the unit or
 * anywhere (E276): what a module's manifest declares is what it has, and this page shows it.
 *
 * Main loop only (a utility). Motion by time (jim_ui_time), smoothed in idle(); draw() only reads. Drawn with paths in
 * the house style (docs/drawing.md): 1.4 px lines in each kind's colour, the towers glass (their sides not filled, as
 * the PS2's are clear), each tower's top an opaque faded tint of its colour. At 42 frames a second: a frame is 2.46 M
 * simulator cycles with every tower up (the stack's screen benchmark then; Gears' 2.55 M runs at 42 on the unit),
 * ADR 0015.
 */
#include "jim/engines/stack.h"

#include <stdint.h>

#include "jim/dsp/osc_sine.h"
#include "jim/gfx.h"
#include "jim/path.h"
#include "jim/ui.h"

#define MODS 48 /* towers at most */

/* The kinds, in the order they stack. */
enum {
    SK_SYNTH, SK_DRUM, SK_TAPE, SK_MIXER, SK_REC, SK_NOTE, SK_EFFECT, SK_MOD, SK_INPUT, SK_CLOCK, SK_UTIL, SK_COUNT
};
static const char *const kind_names[SK_COUNT] = { "synths",  "drums",      "multitrack", "mixer",
                                                  "recorder", "sequencers", "effects",    "modulators",
                                                  "inputs",  "clock",      "utilities" };
/* The four encoder tints first (docs/drawing.md), then seven more: a kind isn't an encoder here (the owner chose the
 * colours with the mockup). */
static const jim_rgb565 kind_colours[SK_COUNT] = {
    JIM_RGB(0x5b, 0x8d, 0xff), JIM_RGB(0xff, 0xa6, 0x00), JIM_RGB(0x1f, 0xe3, 0x9a), JIM_RGB(0xff, 0x6f, 0xa8),
    JIM_RGB(0xff, 0x5a, 0x4a), JIM_RGB(0xff, 0xe1, 0x4b), JIM_RGB(0xb4, 0x8c, 0xff), JIM_RGB(0x4f, 0xe0, 0xff),
    JIM_RGB(0xf0, 0xb8, 0x60), JIM_RGB(0xa6, 0xe3, 0x5a), JIM_RGB(0xd0, 0xd0, 0xd0),
};
#define WHITE JIM_RGB(0xee, 0xee, 0xee)
#define BLUE JIM_RGB(0x5b, 0x8d, 0xff)
#define GREEN JIM_RGB(0x1f, 0xe3, 0x9a)
#define ORANGE JIM_RGB(0xff, 0xa6, 0x00)

/* The project's principles (the owner, 2026-12-07): what the page opens on. */
static const struct {
    const char *lines[2];
    jim_rgb565 colour;
} principles[3] = {
    { { "audio and visual", "performance" }, BLUE },
    { { "user & developer", "experience" }, GREEN },
    { { "built for the", "community" }, ORANGE },
};
static const char *const core_lines[] = { "audio and voices", "keys, encoders", "screen, ui kit", "disk and usb",
                                          "the module abi" };
#define CORE_LINES 5

/* The field, in world units of a quarter (W(x)): a grid cell, a tower's footprint, the plate's thickness, a block and
 * the gap above it. */
#define W(x) ((x) * 4)
#define CELL W(20)
#define FOOT W(12)
#define PLATE W(6)
#define CUBE W(7)
#define CUBE_GAP W(2)
#define MAX_CUBES 10
#define DROP W(110)                     /* a block falls from this high */
#define FALL_MS 380u                    /* and takes this long */
#define STAGGER_MS 50u                  /* each block of a tower this much after the one below */
#define LIFT_MS 250u                    /* a tower taken off rises and is gone */
#define D W(420)                        /* the camera's distance */
#define COS_ELEV 28378                  /* the camera looks down 30 degrees (Q15) */
#define SIN_ELEV 16384
#define YAW0 6467                       /* the field's first angle, in 1/65536 of a turn (about 36 degrees) */
#define YAW_STEP 2712                   /* about 15 degrees a detent */
#define ART_CX 104                      /* the field's middle on the screen */
#define ART_CY 68
#define LIST_X 204                      /* the list on the right */
#define LIST_TOP 6
#define LIST_BOTTOM 130
#define ROW 9
#define LINE 22                         /* 1.4 px (docs/drawing.md) */
#define Q 4096                          /* the smoothed values' one */

typedef struct stack_state {
    const jim_system_installed *mod[MODS];
    uint32_t at[MODS]; /* when it was added (landing) or taken off (lifting), ms */
    uint8_t kind[MODS], cubes[MODS], col[MODS], row[MODS];
    uint8_t lifting[MODS]; /* taken off at `at` */
    uint8_t count, grid;
    int16_t step; /* 0 the principles, 1 the foundation, 1 + n: n towers */
    int32_t overspin; /* detents turned past the end: they only spin the field, and are kept */
    /* What is shown, eased toward what is asked (idle) */
    int32_t yaw;    /* 1/65536 turns */
    int32_t zoom;   /* Q */
    int32_t zc;     /* world units: the height the camera looks at */
    int32_t scroll; /* the list's first row, x 256 */
    int32_t intro;  /* 0: the principles; Q: the field */
    uint32_t last;  /* ms, the last idle() */
    uint8_t started, moving;
    uint8_t runs; /* E271: 0 the field; n: the second page, its row n - 1 selected */
    const jim_system_service *system;
    const jim_power_service *power; /* for the bottom bar's battery: a utility with a draw() draws its own (E281) */
} stack_state;

/* ---- what is installed, in the field's order --------------------------------------------------------------- */

JIM_COLD static int kind_of(const jim_system_installed *m)
{
    switch (m->kind) {
    case JIM_MODULE_SYNTH:
    case JIM_MODULE_SYNTH_EXPRESSION: return SK_SYNTH; /* an expression's page: with its channel's instruments */
    case JIM_MODULE_DRUM:
    case JIM_MODULE_DRUM_EXPRESSION: return SK_DRUM;
    case JIM_MODULE_TAPE: return SK_TAPE;
    case JIM_MODULE_MIXER:
    case JIM_MODULE_MASTER: return SK_MIXER; /* the master's second page: with the mixer (E300) */
    case JIM_MODULE_RECORDER: return SK_REC;
    case JIM_MODULE_NOTE: return SK_NOTE;
    case JIM_MODULE_EFFECT: return SK_EFFECT;
    case JIM_MODULE_MODULATOR: return SK_MOD;
    case JIM_MODULE_INPUT: return SK_INPUT;
    case JIM_MODULE_CLOCK: return SK_CLOCK;
    default: return SK_UTIL;
    }
}

/* A block a doubling of its memory from 64 bytes, 1 to MAX_CUBES. */
JIM_COLD static int cubes_of(uint32_t bytes)
{
    int n = 1;
    for (uint32_t b = 128u; b <= bytes && n < MAX_CUBES; b <<= 1) {
        n++;
    }
    return n;
}

JIM_COLD static void init(void *state, const jim_module_config *config)
{
    stack_state *s = state;
    uint32_t n = 0;
    const jim_system_service *sys = config ? config->system : 0; /* ADR 0020: what is installed is the system's */
    s->power = config ? config->power : 0;
    for (uint32_t i = 0; sys && i < sys->installed_count && n < MODS; i++) {
        const jim_system_installed *m = &sys->installed[i]; /* the core's copy (E288): nothing of another module's */
        /* in the field's order, each kind's in the order given: insert after the last of its kind or earlier */
        const uint8_t k = (uint8_t)kind_of(m);
        uint32_t at = n;
        while (at > 0 && s->kind[at - 1] > k) {
            s->mod[at] = s->mod[at - 1];
            s->kind[at] = s->kind[at - 1];
            s->cubes[at] = s->cubes[at - 1];
            at--;
        }
        s->mod[at] = m;
        s->kind[at] = k;
        s->cubes[at] = (uint8_t)cubes_of(m->state_size);
        n++;
    }
    s->count = (uint8_t)n;
    s->system = sys;
    /* the grid: room for every tower and an empty cell between kinds, at least 5 x 5 */
    uint32_t kinds = 0;
    for (uint32_t i = 0; i < n; i++) {
        kinds += !i || s->kind[i] != s->kind[i - 1];
    }
    uint32_t g = 5;
    while (g * g < n + (kinds ? kinds - 1u : 0u)) {
        g++;
    }
    s->grid = (uint8_t)g;
    uint32_t cell = 0;
    for (uint32_t i = 0; i < n; i++) {
        cell += i && s->kind[i] != s->kind[i - 1]; /* a gap between kinds keeps the clusters apart */
        const uint32_t r = cell / g, c = cell % g;
        s->row[i] = (uint8_t)r;
        s->col[i] = (uint8_t)(r & 1u ? g - 1u - c : c); /* back to front, snaking */
        cell++;
    }
    s->yaw = YAW0;
    s->zoom = Q;
    s->zc = 0;
    s->moving = 1;
}

/* ---- blue --------------------------------------------------------------------------------------------------- */

JIM_COLD static void turn(stack_state *s, int d, uint32_t now)
{
    const int end = s->count + 1;
    if (d > 0 && s->step + d > end) {
        s->overspin += s->step + d - end;
        d = end - s->step;
    }
    int to = s->step + d;
    to = to < 0 ? 0 : to > end ? end : to;
    const int from_n = s->step > 1 ? s->step - 1 : 0, to_n = to > 1 ? to - 1 : 0;
    for (int i = from_n; i < to_n; i++) { /* towers dropping in */
        s->at[i] = now;
        s->lifting[i] = 0;
    }
    for (int i = to_n; i < from_n; i++) { /* towers taken off */
        s->at[i] = now;
        s->lifting[i] = 1;
    }
    s->step = (int16_t)to;
    s->moving = 1;
}

JIM_COLD static void handle_event(void *state, const jim_event *event)
{
    stack_state *s = state;
    if (event->type == JIM_EVENT_TURN && event->param == 0u) {
        turn(s, event->value, jim_ui_time());
    } else if (event->type == JIM_EVENT_TURN && event->param == 3u && s->count) { /* orange: the second page's rows */
        const int to = (int)s->runs + event->value;
        s->runs = (uint8_t)(to < 0 ? 0 : to > s->count ? s->count : to);
    }
}

/* ---- motion ------------------------------------------------------------------------------------------------- */

JIM_COLD static int placed(const stack_state *s)
{
    return s->step > 1 ? s->step - 1 : 0;
}

JIM_COLD static int tallest(const stack_state *s)
{
    int t = 0;
    for (int i = 0; i < placed(s); i++) {
        const int h = s->cubes[i] * (CUBE + CUBE_GAP);
        t = h > t ? h : t;
    }
    return t;
}

JIM_COLD static int half_of(const stack_state *s)
{
    return s->grid * CELL / 2 + W(4);
}

/* The list's rows (below): how many, and the one to keep in view. */
JIM_COLD static int list_rows(const stack_state *s, int *focus);

/* v moved toward `to` by k of the way (Q): k = dt / (dt + tc), close to 1 - exp(-dt / tc) */
static int32_t ease(int32_t v, int32_t to, int32_t k)
{
    const int32_t d = to - v;
    return v + (d / Q) * k + ((d % Q) * k) / Q;
}

/* A colour at a/256 of itself over black: depth by a faded tint (docs/drawing.md 4). */
static jim_rgb565 faded(jim_rgb565 c, int a)
{
    const int r = (c >> 11) * a / 256, g = ((c >> 5) & 63) * a / 256, b = (c & 31) * a / 256;
    return (jim_rgb565)((r << 11) | (g << 5) | b);
}

JIM_COLD static void idle(void *state)
{
    stack_state *s = state;
    const uint32_t now = jim_ui_time();
    uint32_t dt = s->started ? now - s->last : 1000u;
    s->started = 1;
    s->last = now;
    dt = dt > 100u ? 100u : dt;
    const int32_t k = !s->moving && dt == 0 ? 0 : (int32_t)(dt * Q / (dt + 120u)); /* about 0.12 s */
    const int32_t k_intro = (int32_t)(dt * Q / (dt + 160u));
    const int32_t t = tallest(s);
    int32_t zoom = Q - t * 9 / 4;                     /* the camera eases out as the towers grow */
    zoom = zoom < Q * 4 / 5 ? Q * 4 / 5 : zoom;
    zoom = zoom * 60 / (half_of(s) / 4);              /* and fits the plate, a little inside: 66 cost 0.1 M */
    const int32_t yaw = YAW0 + (s->step + s->overspin) * YAW_STEP;
    const int32_t zc = PLATE + t * 3 / 10;
    int focus;
    const int rows = list_rows(s, &focus), visible = (LIST_BOTTOM - LIST_TOP) / ROW;
    int want = focus - visible + 2;
    want = want > rows - visible ? rows - visible : want;
    want = want < 0 ? 0 : want;
    s->yaw = ease(s->yaw, yaw, k);
    s->zoom = ease(s->zoom, zoom, k);
    s->zc = ease(s->zc, zc, k);
    s->scroll = ease(s->scroll, want * 256, k);
    s->intro = ease(s->intro, s->step ? Q : 0, k_intro);
    /* settled: everything within a hair of where it goes, nothing falling or lifting */
    int moving = s->yaw - yaw > 8 || yaw - s->yaw > 8 || s->zoom - zoom > 8 || zoom - s->zoom > 8 ||
                 s->zc - zc > 2 || zc - s->zc > 2 || s->scroll - want * 256 > 8 || want * 256 - s->scroll > 8 ||
                 (s->step ? Q - s->intro > 4 : s->intro > 4);
    for (int i = 0; i < s->count && !moving; i++) {
        moving = (i < placed(s) || s->lifting[i]) &&
                 now - s->at[i] < FALL_MS + STAGGER_MS * MAX_CUBES + LIFT_MS;
    }
    if (!moving) { /* land exactly */
        s->yaw = yaw, s->zoom = zoom, s->zc = zc, s->scroll = want * 256, s->intro = s->step ? Q : 0;
    }
    s->moving = (uint8_t)moving;
}

JIM_COLD static int animating(const void *state)
{
    return ((const stack_state *)state)->moving;
}

/* ---- the camera ----------------------------------------------------------------------------------------------- */

typedef struct view {
    int32_t cs, sn, zoom, zc, cx16, cy16;
} view;

typedef struct pt {
    int32_t x, y; /* JIM_SUB units */
} pt;

/* A world point to the screen: turned by the yaw about the vertical, then a perspective camera tilted down. */
static pt project(const view *v, int32_t x, int32_t y, int32_t z, int32_t *depth)
{
    const int32_t xr = (x * v->cs - y * v->sn) >> 15, yr = (x * v->sn + y * v->cs) >> 15, zz = z - v->zc;
    const int32_t up = (zz * COS_ELEV + yr * SIN_ELEV) >> 15;
    int32_t d = D + ((yr * COS_ELEV - zz * SIN_ELEV) >> 15);
    d = d < W(40) ? W(40) : d;
    const int32_t f = v->zoom * D / d; /* Q: pixels a world unit, x 4 */
    if (depth) {
        *depth = d;
    }
    return (pt){ v->cx16 + ((xr * f) >> 10), v->cy16 - ((up * f) >> 10) };
}

static int16_t words[1024]; /* off the stack (docs/drawing.md, speed 8): one path at a time */

/* A box from (x0, y0, z0), w x d x h: the outlines of its faces that face the camera in `colour`, its top filled with
 * `tint`/256 of it (0: not filled), and `seams` lines up its sides (a tower's blocks). Returns the top face's highest
 * point and its middle in `label` (for a name above it). */
static void box(const jim_canvas *c, const view *v, int32_t x0, int32_t y0, int32_t z0, int32_t w, int32_t d,
                int32_t h, jim_rgb565 colour, int alpha, int tint, int seams, pt *label)
{
    /* static, not on the stack: draw() runs on the unit's 4 KB stack, which the audio interrupt shares (docs/drawing.md,
     * speed 8; SOUND30's dry run: 324 bytes left with these local, under the 400 to keep). One box at a time. */
    static pt b[4], t[4], all[8], hull[9];
    static int32_t xs[4], ys[4];
    static int shows[5];
    static jim_path path, top;
    xs[0] = xs[3] = x0, xs[1] = xs[2] = x0 + w;
    ys[0] = ys[1] = y0, ys[2] = ys[3] = y0 + d;
    for (int i = 0; i < 4; i++) {
        b[i] = project(v, xs[i], ys[i], z0, 0);
        t[i] = project(v, xs[i], ys[i], z0 + h, 0);
    }
    /* which faces show: the top (t0..t3), each side (b[i], b[i+1], t[i+1], t[i]) */
    {
        const pt *a = &t[0], *p = &t[1], *q = &t[2];
        shows[0] = (p->x - a->x) * (q->y - a->y) - (p->y - a->y) * (q->x - a->x) <= 0;
    }
    for (int i = 0; i < 4; i++) {
        const pt *a = &b[i], *p = &b[(i + 1) & 3], *q = &t[(i + 1) & 3];
        shows[1 + i] = (p->x - a->x) * (q->y - a->y) - (p->y - a->y) * (q->x - a->x) <= 0;
    }
    /* Its silhouette, the convex hull of its corners, stroked as one closed line (good joins all round). Not filled:
     * hiding what is behind cost 0.92 M cycles a frame (the stack's screen benchmark then), the sides' fills before it 1.8 M. */
    for (int i = 0; i < 4; i++) {
        all[i] = b[i], all[4 + i] = t[i];
    }
    for (int i = 1; i < 8; i++) { /* by x, then y */
        const pt p = all[i];
        int j = i;
        while (j > 0 && (all[j - 1].x > p.x || (all[j - 1].x == p.x && all[j - 1].y > p.y))) {
            all[j] = all[j - 1];
            j--;
        }
        all[j] = p;
    }
    int k = 0; /* Andrew's monotone chain: the lower hull left to right, then the upper back */
    for (int n = 0; n < 8; n++) {
        while (k >= 2 && (hull[k - 1].x - hull[k - 2].x) * (all[n].y - hull[k - 2].y) -
                                 (hull[k - 1].y - hull[k - 2].y) * (all[n].x - hull[k - 2].x) <= 0) {
            k--;
        }
        hull[k++] = all[n];
    }
    for (int n = 6, lower = k + 1; n >= 0; n--) {
        while (k >= lower && (hull[k - 1].x - hull[k - 2].x) * (all[n].y - hull[k - 2].y) -
                                     (hull[k - 1].y - hull[k - 2].y) * (all[n].x - hull[k - 2].x) <= 0) {
            k--;
        }
        hull[k++] = all[n];
    }
    k--; /* the last point is the first again */
    jim_path_begin(&path, words, (int)(sizeof words / sizeof words[0]));
    jim_move(&path, hull[0].x, hull[0].y);
    for (int i = 1; i < k; i++) {
        jim_line_to(&path, hull[i].x, hull[i].y);
    }
    jim_close(&path);
    if (shows[0] && tint) { /* the top: opaque and solid, its edges under the outlines (docs/drawing.md, speed 5) */
        static int16_t top_words[32];
        jim_path_begin(&top, top_words, 32);
        jim_move(&top, t[0].x, t[0].y);
        for (int q = 1; q < 4; q++) {
            jim_line_to(&top, t[q].x, t[q].y);
        }
        jim_close(&top);
        jim_fill_path_solid(c, &top, faded(colour, tint * alpha / 256));
    }
    /* the outlines: the silhouette (still in `path`), then each edge between two faces that show, once */
    for (int i = 0; i < 4; i++) {
        const int side = shows[1 + i], before = shows[1 + ((i + 3) & 3)];
        if (side && shows[0]) { /* the top's edge over this side */
            jim_move(&path, t[i].x, t[i].y);
            jim_line_to(&path, t[(i + 1) & 3].x, t[(i + 1) & 3].y);
        }
        if (side && before) { /* the corner between this side and the one before */
            jim_move(&path, b[i].x, b[i].y);
            jim_line_to(&path, t[i].x, t[i].y);
        }
    }
    /* the seams: a line round the showing sides between each two blocks (a pair, the gap's two edges, cost 0.55 M
     * cycles a frame more than these: the stack's screen benchmark then) */
    const int32_t pitch = (h + CUBE_GAP) / (seams + 1);
    for (int g = 1; g <= seams; g++) {
        {
            const int32_t z = z0 + g * pitch - CUBE_GAP / 2;
            for (int i = 0; i < 4; i++) {
                if (shows[1 + i]) {
                    /* along the vertical edges, between their ends: a fraction of a pixel from projecting it */
                    const int32_t f = (z - z0) * 256 / h, j = (i + 1) & 3;
                    const pt p0 = { b[i].x + (t[i].x - b[i].x) * f / 256, b[i].y + (t[i].y - b[i].y) * f / 256 };
                    const pt p1 = { b[j].x + (t[j].x - b[j].x) * f / 256, b[j].y + (t[j].y - b[j].y) * f / 256 };
                    jim_move(&path, p0.x, p0.y);
                    jim_line_to(&path, p1.x, p1.y);
                }
            }
        }
    }
    jim_style st = JIM_STYLE(colour);
    st.width = LINE;
    st.alpha = alpha;
    jim_stroke(c, &path, &st);
    if (label) {
        int32_t high = t[0].y, mx = 0;
        for (int q = 0; q < 4; q++) {
            high = t[q].y < high ? t[q].y : high;
            mx += t[q].x;
        }
        *label = (pt){ mx / 4, high };
    }
}

/* ---- the field ------------------------------------------------------------------------------------------------ */

typedef struct item {
    int32_t depth, z;
    uint8_t mod, from, to; /* a tower's blocks from..to-1, at height z (above where they rest) */
    int16_t alpha;
} item;

/* E288: every push is bounded by ITEMS. Many towers let go at once (thirty detents in one turn) made more items than
 * this holds: the landed and the lifting pushes weren't bounded, wrote past the array into `tops` and `landed`, and
 * the drawing then read a tower index from there (251, say) and the state's bytes that far out. Privileged nobody
 * noticed; isolated it was a read outside its memory, and the module was stopped (the unit, E290). It now holds
 * every tower's most (it held MODS + MAX_CUBES + 4, and blocks past that weren't drawn while they fell). */
static item items[MODS * MAX_CUBES]; /* a tower: its landed blocks as one item and each falling block, MAX_CUBES at most */
#define ITEMS ((int)(sizeof items / sizeof items[0]))
static pt tops[MODS]; /* each landed tower's top, for its kind's name */
static uint8_t landed[MODS];

JIM_COLD static void cell_of(const stack_state *s, int i, int32_t *x, int32_t *y)
{
    *x = -s->grid * CELL / 2 + s->col[i] * CELL + (CELL - FOOT) / 2;
    *y = -s->grid * CELL / 2 + s->row[i] * CELL + (CELL - FOOT) / 2;
}

JIM_COLD static void draw_field(const stack_state *s, const jim_canvas *c, int dy)
{
    const uint32_t now = jim_ui_time();
    const jim_phase phase = (jim_phase)((uint32_t)s->yaw << 16);
    const view v = { jim_sine_q15_at(phase + 0x40000000u), jim_sine_q15_at(phase), s->zoom, s->zc, ART_CX * JIM_SUB,
                     (ART_CY + dy) * JIM_SUB };
    const int32_t half = half_of(s), g = s->grid * CELL / 2;
    /* the foundation: on black, lines only */
    box(c, &v, -half, -half, 0, 2 * half, 2 * half, PLATE, WHITE, 256, 0, 0, 0);
    { /* its grid, faint */
        jim_path path;
        jim_path_begin(&path, words, (int)(sizeof words / sizeof words[0]));
        for (int i = 0; i <= s->grid; i++) {
            const int32_t u = -g + i * CELL;
            pt a = project(&v, u, -g, PLATE, 0), b = project(&v, u, g, PLATE, 0);
            jim_move(&path, a.x, a.y);
            jim_line_to(&path, b.x, b.y);
            a = project(&v, -g, u, PLATE, 0), b = project(&v, g, u, PLATE, 0);
            jim_move(&path, a.x, a.y);
            jim_line_to(&path, b.x, b.y);
        }
        jim_style st = JIM_STYLE(faded(WHITE, 56)); /* dim, opaque: blending cost more */
        st.width = 16;
        jim_stroke(c, &path, &st);
    }
    /* what to draw: each tower's landed blocks as one, each block still falling on its own, a tower lifting off */
    int n = 0;
    const int towers = placed(s);
    for (int i = 0; i < s->count; i++) {
        landed[i] = 0;
        int32_t x, y, depth;
        cell_of(s, i, &x, &y);
        (void)project(&v, x + FOOT / 2, y + FOOT / 2, 0, &depth);
        const uint32_t age = now - s->at[i];
        if (i >= towers) {
            if (s->lifting[i] && age < LIFT_MS && n < ITEMS) { /* rising, fading */
                const int32_t t = (int32_t)(age * 256u / LIFT_MS);
                items[n++] = (item){ depth, DROP / 2 * t / 256 * t / 256, (uint8_t)i, 0, s->cubes[i],
                                     (int16_t)(256 - t) };
            }
            continue;
        }
        int down = 0;
        for (int j = 0; j < s->cubes[i]; j++) { /* blocks landed: each STAGGER_MS after the one below */
            down += age >= FALL_MS + (uint32_t)j * STAGGER_MS;
        }
        if (down && n < ITEMS) {
            items[n++] = (item){ depth, 0, (uint8_t)i, 0, (uint8_t)down, 256 };
            landed[i] = 1;
        }
        for (int j = down; j < s->cubes[i] && n < ITEMS; j++) {
            if (age < (uint32_t)j * STAGGER_MS) {
                continue; /* not let go yet */
            }
            const int32_t t = (int32_t)((age - (uint32_t)j * STAGGER_MS) * 256u / FALL_MS); /* 0..255 */
            items[n++] = (item){ depth, DROP - DROP * t / 256 * t / 256, (uint8_t)i, (uint8_t)j, (uint8_t)(j + 1),
                                 (int16_t)(t * 3 > 256 ? 256 : t * 3) };
        }
    }
    /* far before near; at one place, lower first */
    for (int i = 1; i < n; i++) {
        const item it = items[i];
        int j = i;
        while (j > 0 && (items[j - 1].depth < it.depth ||
                         (items[j - 1].depth == it.depth && items[j - 1].z + items[j - 1].from * (CUBE + CUBE_GAP) >
                                                                it.z + it.from * (CUBE + CUBE_GAP)))) {
            items[j] = items[j - 1];
            j--;
        }
        items[j] = it;
    }
    const int newest = towers - 1;
    for (int k = 0; k < n; k++) {
        const item *it = &items[k];
        int32_t x, y;
        cell_of(s, it->mod, &x, &y);
        const int32_t z0 = PLATE + CUBE_GAP + it->from * (CUBE + CUBE_GAP) + it->z;
        const int blocks = it->to - it->from;
        const int32_t h = blocks * (CUBE + CUBE_GAP) - CUBE_GAP;
        const int rest = it->z == 0 && it->alpha == 256;
        box(c, &v, x, y, z0, FOOT, FOOT, h, kind_colours[s->kind[it->mod]], it->alpha, it->mod == newest ? 82 : 36,
            blocks - 1, rest && it->from == 0 ? &tops[it->mod] : 0);
    }
    /* each kind's name above its tallest landed tower; the newest's kind first, one that would cover another left out
     * (the list names them all) */
    static int16_t taken[SK_COUNT][3];
    int names = 0;
    for (int pass = 0; pass < 2; pass++) {
        for (int k = 0; k < SK_COUNT; k++) {
            const int first = newest >= 0 && s->kind[newest] == k;
            if (first != !pass) {
                continue;
            }
            int best = -1;
            for (int i = 0; i < towers; i++) {
                if (s->kind[i] == k && landed[i] && (best < 0 || tops[i].y < tops[best].y)) {
                    best = i;
                }
            }
            if (best < 0) {
                continue;
            }
            const int w = jim_text_width(1, kind_names[k]) + 3;
            int x = tops[best].x / JIM_SUB - w / 2;
            x = x < 2 ? 2 : x > LIST_X - 6 - w ? LIST_X - 6 - w : x;
            const int y = tops[best].y / JIM_SUB - 11;
            int clear = 1;
            for (int r = 0; r < names && clear; r++) {
                clear = !(x < taken[r][0] + taken[r][2] + 2 && taken[r][0] < x + w + 2 && y < taken[r][1] + 11 &&
                          taken[r][1] < y + 11);
            }
            if (!clear) {
                continue;
            }
            taken[names][0] = (int16_t)x, taken[names][1] = (int16_t)y, taken[names][2] = (int16_t)w;
            names++;
            jim_fill(c, x - 1, y - 2, x - 1 + w, y + 9, JIM_BLACK);
            jim_text(c, x + 1, y, 1, kind_names[k], kind_colours[k]);
        }
    }
    if (!towers) {
        jim_text(c, 4, 98 + dy, 1, "jimos", WHITE);
    }
}

/* ---- the list ------------------------------------------------------------------------------------------------- */

enum { R_HEAD, R_CORE, R_BULLET, R_NEWEST, R_SUB };
typedef struct row {
    const char *text;
    jim_rgb565 colour;
    uint8_t type;
} row;
static row rows[2 + CORE_LINES + 2 * SK_COUNT + MODS];
static char heads[SK_COUNT][JIM_UI_NAME_MAX];
static char sub[JIM_UI_NAME_MAX];

JIM_COLD static int build_rows(const stack_state *s, int *focus)
{
    int n = 0;
    rows[n++] = (row){ "jimos", WHITE, R_HEAD };
    for (int i = 0; i < CORE_LINES; i++) {
        rows[n++] = (row){ core_lines[i], JIM_UI_DIM, R_CORE };
    }
    *focus = n - 1;
    const int towers = placed(s);
    for (int k = 0; k < SK_COUNT; k++) {
        int have = 0;
        for (int i = 0; i < towers; i++) {
            have += s->kind[i] == k;
        }
        if (!have) {
            continue;
        }
        char number[12];
        jim_decimal(number, have);
        jim_str_copy(heads[k], JIM_UI_NAME_MAX, kind_names[k]);
        jim_str_append(heads[k], JIM_UI_NAME_MAX, " ");
        jim_str_append(heads[k], JIM_UI_NAME_MAX, number);
        rows[n++] = (row){ heads[k], kind_colours[k], R_HEAD };
        for (int i = 0; i < towers; i++) {
            if (s->kind[i] != k) {
                continue;
            }
            const int newest = i == towers - 1;
            rows[n++] = (row){ s->mod[i]->name, kind_colours[k], (uint8_t)(newest ? R_NEWEST : R_BULLET) };
            if (newest) { /* what its tower measures: the memory it asks for */
                const uint32_t bytes = s->mod[i]->state_size;
                char a[12], b[12];
                jim_str_copy(sub, sizeof sub, "memory ");
                if (bytes < 1024u) {
                    jim_decimal(a, (int32_t)bytes);
                    jim_str_append(sub, sizeof sub, a);
                    jim_str_append(sub, sizeof sub, " b");
                } else {
                    jim_decimal(a, (int32_t)(bytes / 1024u));
                    jim_decimal(b, (int32_t)((bytes % 1024u) * 10u / 1024u));
                    jim_str_append(sub, sizeof sub, a);
                    jim_str_append(sub, sizeof sub, ".");
                    jim_str_append(sub, sizeof sub, b);
                    jim_str_append(sub, sizeof sub, " kb");
                }
                rows[n++] = (row){ sub, JIM_UI_DIM, R_SUB };
                *focus = n - 1;
            }
        }
    }
    return n;
}

JIM_COLD static int list_rows(const stack_state *s, int *focus)
{
    return build_rows(s, focus);
}

JIM_COLD static void draw_list(const stack_state *s, const jim_canvas *c, int dy)
{
    int focus;
    const int n = build_rows(s, &focus), visible = (LIST_BOTTOM - LIST_TOP) / ROW;
    for (int i = 0; i < n; i++) {
        const int y = LIST_TOP + i * ROW - s->scroll * ROW / 256;
        if (y < LIST_TOP - 1 || y + JIM_GLYPH_H > LIST_BOTTOM) {
            continue;
        }
        const row *r = &rows[i];
        const int sy = y + dy;
        if (r->type == R_HEAD) {
            jim_text(c, LIST_X, sy, 1, r->text, r->colour);
            jim_fill(c, LIST_X, sy + 8, c->width - 6, sy + 9, faded(r->colour, 96));
        } else if (r->type == R_CORE) {
            jim_fill(c, LIST_X + 2, sy + 3, LIST_X + 5, sy + 4, JIM_UI_DIM);
            jim_text(c, LIST_X + 9, sy, 1, r->text, JIM_UI_DIM);
        } else if (r->type == R_SUB) {
            jim_text(c, LIST_X + 9, sy, 1, r->text, JIM_UI_DIM);
        } else {
            jim_fill(c, LIST_X + 2, sy + 2, LIST_X + 5, sy + 5, r->colour);
            jim_text(c, LIST_X + 9, sy, 1, r->text, r->type == R_NEWEST ? WHITE : r->colour);
        }
    }
    if (n > visible) { /* a thin mark at the right edge: where the list is */
        const int span = LIST_BOTTOM - LIST_TOP, h = span * visible / n;
        const int y = LIST_TOP + (span - h) * s->scroll / 256 / (n - visible);
        jim_fill(c, c->width - 3, LIST_TOP + dy, c->width - 2, LIST_BOTTOM + dy, JIM_DARK);
        jim_fill(c, c->width - 3, y + dy, c->width - 2, y + h + dy, JIM_UI_DIM);
    }
}

/* ---- the page ------------------------------------------------------------------------------------------------- */

/* ---- the second page (E271): how each module runs, and what it declares that changes the unit ---------------- */

#define RUNS_TEXT 40
static jim_ui_row runs_rows[MODS];
static char runs_text[MODS][RUNS_TEXT];

/* A module in words: "privileged"; isolated: each capability it declares that keeps or changes something on the unit
 * ("storage", "screen-set"), or "isolated" with neither; "built in": not a module file. */
JIM_COLD static void runs_words(const stack_state *s, const jim_system_installed *m, char *text)
{
    const jim_system_service *sys = s->system;
    if (!sys || !sys->capability || m->runs == JIM_SYSTEM_BUILT_IN) {
        jim_str_copy(text, RUNS_TEXT, "built in");
        return;
    }
    if (m->runs == JIM_SYSTEM_PRIVILEGED) {
        jim_str_copy(text, RUNS_TEXT, "privileged");
        return;
    }
    text[0] = 0;
    for (uint32_t bit = 0x100u; bit; bit <<= 1) {
        const char *name = m->changes & bit ? sys->capability(bit) : 0;
        if (name) {
            jim_str_append(text, RUNS_TEXT, text[0] ? ", " : "");
            jim_str_append(text, RUNS_TEXT, name);
        }
    }
    if (!text[0]) {
        jim_str_copy(text, RUNS_TEXT, "isolated");
    }
}

JIM_COLD static void draw_runs(const stack_state *s, const jim_canvas *c)
{
    for (int i = 0; i < s->count; i++) {
        runs_words(s, s->mod[i], runs_text[i]);
        runs_rows[i] = (jim_ui_row){ s->mod[i]->name, runs_text[i], { 0, 0, 0 } };
    }
    jim_ui_list(c, runs_rows, s->count, s->runs - 1);
    jim_ui_note("stack.page", "runs", 0, 0, 0, 0);
}

/* The bottom bar, as the core draws it over a page of the kit's blocks: a utility with its own draw() has the whole
 * screen (E281), so the bar is its own to draw. */
JIM_COLD static void draw_bar(const stack_state *s, const jim_canvas *c)
{
    const jim_power_status *p = s->power ? s->power->state : 0;
    jim_ui_bar(c, "utilities", "stack", p ? p->percent : -1, p ? p->charging : 0, 1, 0);
}

JIM_COLD static void draw(const void *state, const struct jim_canvas *canvas)
{
    const stack_state *s = state;
    const jim_canvas *c = canvas;
    if (s->runs) {
        jim_fill(c, 0, 0, c->width, c->height, JIM_BLACK);
        draw_runs(s, c);
        draw_bar(s, c);
        return;
    }
    const jim_rect safe = jim_ui_safe();
    const int bar = (safe.y1 < c->height ? safe.y1 : c->height) - JIM_UI_BAR_H; /* the bottom bar's top */
    jim_fill(c, 0, 0, c->width, c->height, JIM_BLACK);
    const int scroll = s->intro * bar / Q; /* the principles scroll up and away, the field follows them */
    if (s->intro < Q) {
        int y = 10 - scroll;
        for (int p = 0; p < 3; p++) {
            jim_fill(c, 48, y + 3, 56, y + 11, principles[p].colour);
            jim_text(c, 66, y, 2, principles[p].lines[0], principles[p].colour);
            jim_text(c, 66, y + 16, 2, principles[p].lines[1], WHITE);
            y += 42;
        }
    }
    if (s->intro > 0) {
        draw_field(s, c, bar - scroll);
        draw_list(s, c, bar - scroll);
    }
    jim_fill(c, 0, bar, c->width, c->height, JIM_BLACK); /* under the bottom bar: nothing slides there */
    /* for sessions (tests/ui) */
    char n[12];
    jim_decimal(n, s->step);
    jim_ui_note("stack.step", n, 0, 0, 0, 0);
    jim_decimal(n, placed(s));
    jim_ui_note("stack.towers", n, 0, 0, 0, 0);
    jim_decimal(n, s->overspin);
    jim_ui_note("stack.spin", n, 0, 0, 0, 0);
    jim_ui_note("stack.newest", placed(s) ? s->mod[placed(s) - 1]->name : "", 0, 0, 0, 0);
    if (!s->step) {
        jim_ui_note("stack.principle", principles[0].lines[0], 66, 10, 0, 0);
    }
    draw_bar(s, c);
}

const jim_module jim_engine_stack = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_UTILITY,
    .id = "org.jimos.stack",
    .name = "stack",
    .state_size = sizeof(stack_state),
    .state_align = 4,
    .params = { [0] = { "build", 0 }, [3] = { "runs", 0 } },
    .help = { "jimos and what is installed on it", "a tower's height: the memory it asks for",
              "past the end, blue spins the field", "runs: privileged or isolated, what it keeps" },
    .init = init,
    .handle_event = handle_event,
    .draw = draw,
    .animating = animating,
    .idle = idle,
};
