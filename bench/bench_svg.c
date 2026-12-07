/*
 * The SVG prototype (bench/svg/, docs/plans/svg.md, E158) in the Blackfin simulator: parsing the test art (option A's
 * load), drawing it with the exact-area filler and stroker from the parsed scene and from the build-time one (option
 * B), drawing the same flattened curves with today's jim_polyline and jim_polygon (option C), whole (idle() into big
 * memory, Gears' way) and in 20-row strips (draw(), as the shell calls it); and parts redrawn by id.
 *
 * Simulator cycles are an instruction-level estimate with no cache, SDRAM or stall model (docs/architecture.md); on
 * the unit, drawing has run 4-5x these figures (E151).
 */
#include "jim/gfx.h"
#include "jim/platform/sim.h"
#include "svg/svgp.h"

#include "svg/art_svg.h"
#include "svg/scene_portrait.h"

#define W 320
#define H 160
#define STRIP 20
#define CELLS (12800 / 4) /* idle_scratch on the unit: the 12.8 KB strip buffer */

static jim_rgb565 screen[W * H] __attribute__((aligned(4)));
static int32_t acc[CELLS];
static const svgp_raster raster = { acc, CELLS };
static int32_t big_acc[W * H / 2]; /* 100 KB: every test shape in one band (big memory on the unit, not L1) */
static const svgp_raster big_raster = { big_acc, W * H / 2 };

static svgp_shape shapes[512];
static int16_t words[16384];
static char names[4096];
static svgp_shape built_shapes[sizeof scene_portrait_shapes / sizeof scene_portrait_shapes[0]];

static unsigned length(const char *s)
{
    unsigned n = 0;
    while (s[n]) {
        n++;
    }
    return n;
}

static void clear(void)
{
    uint32_t *p = (uint32_t *)screen;
    for (unsigned i = 0; i < sizeof screen / 4; i++) {
        p[i] = 0;
    }
}

static uint32_t hash(void)
{
    uint32_t h = 2166136261u;
    for (unsigned i = 0; i < W * H; i++) {
        h = (h ^ screen[i]) * 16777619u;
    }
    return h;
}

static void say(const char *a, const char *b, uint32_t v, const char *unit)
{
    jim_sim_puts("svg | ");
    jim_sim_puts(a);
    jim_sim_puts(b);
    jim_sim_puts(" | ");
    jim_sim_put_u32(v);
    jim_sim_puts(unit);
    jim_sim_puts("\n");
}

static int parse(svgp_scene *s, const char *text)
{
    *s = (svgp_scene){ shapes, words, names, 0, 512, 0, 16384, 0, 4096 };
    return svgp_parse(s, text, length(text));
}

/* Today's way (option C): each shape's flattened curves, jim_polygon then jim_polyline. */
typedef struct today_arg {
    const svgp_shape *sh;
    const jim_canvas *c;
    int fill;
} today_arg;

static void today_cb(const jim_point *p, int n, int closed, void *arg)
{
    const today_arg *t = arg;
    if (t->fill) {
        jim_polygon(t->c, p, n, t->sh->fill);
    } else {
        jim_polyline(t->c, p, n, closed, t->sh->width, t->sh->stroke, 256);
    }
}

static void no_cb(const jim_point *p, int n, int closed, void *arg)
{
    (void)p, (void)n, (void)closed, (void)arg;
}

static jim_point pts[2048];

static void draw_today(const jim_canvas *c, const svgp_scene *s)
{
    for (unsigned i = 0; i < s->count; i++) {
        const svgp_shape *sh = &s->shapes[i];
        if (sh->box[3] < c->y0 * JIM_SUB || sh->box[1] >= (c->y0 + c->height) * JIM_SUB) {
            continue; /* the shape's box misses the strip: as a hand-written screen would test */
        }
        today_arg t = { sh, c, 1 };
        if (sh->has_fill) {
            svgp_flatten(s->words + sh->path, pts, 2048, today_cb, &t);
        }
        t.fill = 0;
        if (sh->has_stroke) {
            svgp_flatten(s->words + sh->path, pts, 2048, today_cb, &t);
        }
    }
}

static uint32_t whole_big(const svgp_scene *s)
{
    const jim_canvas c = { screen, W, H, W, 0, 0, 0 };
    clear();
    const uint32_t t0 = jim_cycles();
    svgp_draw(&big_raster, &c, s);
    return jim_cycles() - t0;
}

static uint32_t whole(const svgp_scene *s, int today)
{
    const jim_canvas c = { screen, W, H, W, 0, 0, 0 };
    clear();
    const uint32_t t0 = jim_cycles();
    if (today) {
        draw_today(&c, s);
    } else {
        svgp_draw(&raster, &c, s);
    }
    return jim_cycles() - t0;
}

static uint32_t strips(const svgp_scene *s, int today)
{
    clear();
    uint32_t total = 0;
    for (int y = 0; y < H; y += STRIP) {
        const jim_canvas c = { screen + y * W, W, STRIP, W, 0, y, 0 };
        const uint32_t t0 = jim_cycles();
        if (today) {
            draw_today(&c, s);
        } else {
            svgp_draw(&raster, &c, s);
        }
        total += jim_cycles() - t0;
    }
    return total;
}

static void art(const char *name, const char *text)
{
    svgp_scene s;
    uint32_t t0 = jim_cycles();
    const int e = parse(&s, text);
    const uint32_t parse_cycles = jim_cycles() - t0;
    if (e) {
        say(name, ": parse error", (uint32_t)e, "");
        return;
    }
    say(name, ": parse (option A's load)", parse_cycles, " cycles");
    say(name, ": parse, a byte of SVG", parse_cycles / length(text), " cycles");
    say(name, ": scene (shapes + path words + names)",
        s.count * (uint32_t)sizeof(svgp_shape) + s.used * 2u + s.names_used, " bytes");
    uint32_t points = 0;
    t0 = jim_cycles();
    for (unsigned i = 0; i < s.count; i++) {
        points += (uint32_t)svgp_flatten(s.words + s.shapes[i].path, pts, 2048, no_cb, 0);
    }
    say(name, ": flattening alone (every shape once)", jim_cycles() - t0, " cycles");
    say(name, ": flattened points", points, "");
    say(name, ": new filler, whole screen", whole(&s, 0), " cycles");
    jim_sim_puts("svg | ");
    jim_sim_puts(name);
    jim_sim_puts(": new filler's hash | ");
    jim_sim_put_hex32(hash());
    jim_sim_puts("\n");
    say(name, ": new filler, 8 strips of 20 rows", strips(&s, 0), " cycles");
    say(name, ": new filler, whole screen, 100 KB of cells (one band a shape)", whole_big(&s), " cycles");
    say(name, ": today's lines, whole screen", whole(&s, 1), " cycles");
    say(name, ": today's lines, 8 strips of 20 rows", strips(&s, 1), " cycles");
}

static void turn(svgp_shape *sh, void *arg)
{
    const int16_t *cs = arg;
    sh->cos = cs[0];
    sh->sin = cs[1];
    sh->px = cs[2];
    sh->py = cs[3];
}

static unsigned collected;

static void collect(svgp_shape *sh, void *arg)
{
    (void)arg;
    built_shapes[collected++] = *sh;
}

static void parts(void)
{
    svgp_scene s;
    parse(&s, art_portrait);
    const jim_canvas c = { screen, W, H, W, 0, 0, 0 };
    /* the hair swayed: a turn of the group about the crown, its boxes recomputed, it alone redrawn */
    const int16_t cs[4] = { 32702, 2057, 160 * JIM_SUB, 60 * JIM_SUB }; /* about 3.6 degrees */
    uint32_t t0 = jim_cycles();
    const int n = svgp_find(&s, "hair", turn, (void *)cs);
    for (unsigned i = 0; i < s.count; i++) {
        if (s.shapes[i].cos) {
            svgp_update_box(&s, &s.shapes[i]);
        }
    }
    say("portrait: hair found by id and turned (", "70 shapes): bind and boxes", jim_cycles() - t0, " cycles");
    (void)n;
    svgp_scene hair = s;
    unsigned k = 0;
    for (unsigned i = 0; i < s.count; i++) {
        if (s.shapes[i].cos) {
            built_shapes[k++] = s.shapes[i];
        }
    }
    hair.shapes = built_shapes;
    hair.count = (uint16_t)k;
    clear();
    t0 = jim_cycles();
    svgp_draw(&raster, &c, &hair);
    say("portrait: the hair alone redrawn", "", jim_cycles() - t0, " cycles");
    /* a Toad-sized moving part: the mouth and both pupils, found by id, then drawn alone */
    static const char *const ids[] = { "mouth", "pupil_l", "pupil_r" };
    collected = 0;
    for (unsigned i = 0; i < 3; i++) {
        svgp_find(&s, ids[i], collect, 0);
    }
    k = collected;
    hair.shapes = built_shapes;
    hair.count = (uint16_t)k;
    clear();
    t0 = jim_cycles();
    svgp_draw(&raster, &c, &hair);
    say("portrait: the mouth and pupils alone redrawn (a Toad frame's moving part)", "", jim_cycles() - t0, " cycles");
    clear();
    t0 = jim_cycles();
    draw_today(&c, &hair);
    say("portrait: the mouth and pupils alone, today's lines", "", jim_cycles() - t0, " cycles");
}

static void built(void)
{
    /* Option B: the scene made at build time (bench/svg/host emit portrait), read from constants. */
    for (unsigned i = 0; i < sizeof built_shapes / sizeof built_shapes[0]; i++) {
        built_shapes[i] = scene_portrait_shapes[i];
    }
    const svgp_scene s = { built_shapes, (int16_t *)scene_portrait_words, (char *)scene_portrait_names,
                           (uint16_t)(sizeof built_shapes / sizeof built_shapes[0]), 0,
                           sizeof scene_portrait_words / 2, 0, sizeof scene_portrait_names, 0 };
    say("portrait, built at build time (option B): whole screen", "", whole(&s, 0), " cycles");
    jim_sim_puts("svg | portrait, built: hash | ");
    jim_sim_put_hex32(hash());
    jim_sim_puts("\n");
}

static volatile int32_t va = 123456789, vb = 3457, vsink;
static volatile uint32_t vua = 123456789u, vub = 3457u;

/* What a division costs here: the Blackfin has no divide instruction, so C's / and % are library calls. */
static void divisions(void)
{
    uint32_t t0 = jim_cycles();
    for (int i = 0; i < 100; i++) {
        vsink = va / vb;
    }
    say("a signed division (C's /), with its loop", "", (jim_cycles() - t0) / 100, " cycles");
    t0 = jim_cycles();
    for (int i = 0; i < 100; i++) {
        vsink = (int32_t)(vua / vub);
    }
    say("an unsigned division, with its loop", "", (jim_cycles() - t0) / 100, " cycles");
    t0 = jim_cycles();
    for (int i = 0; i < 100; i++) {
        vsink = va * vb;
    }
    say("a multiply, with its loop", "", (jim_cycles() - t0) / 100, " cycles");
}

static void primitives(void)
{
    divisions();
    const jim_canvas c = { screen, W, H, W, 0, 0, 0 };
    clear();
    uint32_t t0 = jim_cycles();
    for (int i = 0; i < 16; i++) {
        jim_line(&c, 4 * JIM_SUB, (10 + i * 8) * JIM_SUB + i, 104 * JIM_SUB, (30 + i * 8) * JIM_SUB + i, 24, JIM_WHITE, 256);
    }
    say("a line 100 px, 1.5 px wide, 11 degrees: today", "", (jim_cycles() - t0) / 16, " cycles");
    t0 = jim_cycles();
    for (int i = 0; i < 16; i++) {
        const int16_t path[] = { SVGP_MOVE, (int16_t)(4 * JIM_SUB), (int16_t)((10 + i * 8) * JIM_SUB + i), SVGP_LINE,
                                 (int16_t)(104 * JIM_SUB), (int16_t)((30 + i * 8) * JIM_SUB + i), SVGP_END };
        svgp_stroke_path(&raster, &c, path, 24, SVGP_BUTT, SVGP_MITER, JIM_WHITE, 256);
    }
    say("a line 100 px, 1.5 px wide, 11 degrees: new", "", (jim_cycles() - t0) / 16, " cycles");
    t0 = jim_cycles();
    for (int i = 0; i < 16; i++) {
        const int16_t path[] = { SVGP_MOVE, (int16_t)(4 * JIM_SUB), (int16_t)((10 + i * 8) * JIM_SUB + i), SVGP_LINE,
                                 (int16_t)(6 * JIM_SUB), (int16_t)((11 + i * 8) * JIM_SUB + i), SVGP_END };
        svgp_stroke_path(&raster, &c, path, 22, SVGP_BUTT, SVGP_MITER, JIM_WHITE, 256);
    }
    say("a segment 2 px (a gear rim's): new, a call", "", (jim_cycles() - t0) / 16, " cycles");
    /* a disc 24 px across, filled */
    static const char disc[] = "<svg viewBox=\"0 0 320 160\"><circle fill=\"#FFFFFF\" cx=\"60.3\" cy=\"60.2\" r=\"12\"/></svg>";
    svgp_scene s;
    parse(&s, disc);
    t0 = jim_cycles();
    svgp_draw(&raster, &c, &s);
    say("a disc r 12, filled: new", "", jim_cycles() - t0, " cycles");
    t0 = jim_cycles();
    draw_today(&c, &s);
    say("a disc r 12, filled: today (not anti-aliased)", "", jim_cycles() - t0, " cycles");
}

int main(void)
{
    primitives();
    art("gear", art_gear);
    art("circles", art_circles);
    art("portrait", art_portrait);
    built();
    parts();
    return 0;
}
