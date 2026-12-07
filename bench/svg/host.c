/*
 * The SVG prototype on the host (docs/plans/svg.md, E158). Not part of any build: compile by hand, see the usage.
 *
 *   host render OUT_DIR       each test art drawn by the new filler and by today's lines, as PPM images
 *   host quality              coverage error against a 16x16 supersampled reference: circles and lines
 *   host emit NAME            the art parsed into a scene, printed as a C header (option B's converter)
 *   host fuzz N               N mutated copies of the portrait parsed and drawn (run under ASan and UBSan)
 *
 * cc -std=c17 -O1 -g -fsanitize=address,undefined -Icore/gfx/include -Ibench/svg bench/svg/host.c \
 *    bench/svg/raster.c bench/svg/parse.c core/gfx/src/gfx.c core/gfx/src/shapes.c -lm -o /tmp/svghost
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "art_svg.h"
#include "svgp.h"

#define W 320
#define H 160
#define CELLS (12800 / 4) /* idle_scratch on the unit: the 12.8 KB strip buffer */

static jim_rgb565 screen[W * H];
static int32_t acc[CELLS];
static const svgp_raster raster = { acc, CELLS };
static const jim_canvas canvas = { screen, W, H, W, 0, 0, 0 };

static svgp_shape shapes[512];
static int16_t words[16384];
static char names[4096];

static int parse(svgp_scene *s, const char *text, size_t len)
{
    *s = (svgp_scene){ shapes, words, names, 0, 512, 0, 16384, 0, 4096 };
    return svgp_parse(s, text, len);
}

static void clear(void)
{
    memset(screen, 0, sizeof screen);
}

static void ppm(const char *path)
{
    FILE *f = fopen(path, "wb");
    if (!f) {
        perror(path);
        exit(1);
    }
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    for (int i = 0; i < W * H; i++) {
        const unsigned p = screen[i];
        const unsigned char rgb[3] = { (unsigned char)((p >> 11) << 3 | (p >> 13)),
                                       (unsigned char)(((p >> 5) & 63) << 2 | ((p >> 9) & 3)),
                                       (unsigned char)((p & 31) << 3 | ((p >> 2) & 7)) };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

/* Today's way: each shape's curves flattened (the same points), filled with jim_polygon, stroked with
 * jim_polyline. */
typedef struct today_arg {
    const svgp_shape *sh;
    int fill;
} today_arg;

static void today_cb(const jim_point *p, int n, int closed, void *arg)
{
    const today_arg *t = arg;
    if (t->fill) {
        jim_polygon(&canvas, p, n, t->sh->fill);
    } else {
        jim_polyline(&canvas, p, n, closed, t->sh->width, t->sh->stroke, 256);
    }
}

static void draw_today(const svgp_scene *s)
{
    static jim_point pts[2048];
    for (unsigned i = 0; i < s->count; i++) {
        const svgp_shape *sh = &s->shapes[i];
        today_arg t = { sh, 1 };
        if (sh->has_fill) {
            svgp_flatten(s->words + sh->path, pts, 2048, today_cb, &t);
        }
        t.fill = 0;
        if (sh->has_stroke) {
            svgp_flatten(s->words + sh->path, pts, 2048, today_cb, &t);
        }
    }
}

static const struct {
    const char *name, *text;
} arts[] = { { "gear", art_gear }, { "circles", art_circles }, { "portrait", art_portrait } };

static void render(const char *dir)
{
    char path[512];
    for (unsigned i = 0; i < sizeof arts / sizeof arts[0]; i++) {
        svgp_scene s;
        const int e = parse(&s, arts[i].text, strlen(arts[i].text));
        printf("%s: parse %d, %u shapes, %u path words (%u bytes), %u name bytes, %zu bytes of shapes\n", arts[i].name,
               e, s.count, s.used, s.used * 2, s.names_used, s.count * sizeof(svgp_shape));
        clear();
        svgp_draw(&raster, &canvas, &s);
        uint32_t h = 2166136261u; /* the Blackfin benchmark's hash: the same bits on both */
        for (int k = 0; k < W * H; k++) {
            h = (h ^ screen[k]) * 16777619u;
        }
        printf("  new filler's hash 0x%08x\n", h);
        snprintf(path, sizeof path, "%s/%s-new.ppm", dir, arts[i].name);
        ppm(path);
        clear();
        draw_today(&s);
        snprintf(path, sizeof path, "%s/%s-today.ppm", dir, arts[i].name);
        ppm(path);
        for (int k = 0; k < CELLS; k++) {
            if (acc[k]) {
                printf("  the accumulator wasn't left clear at %d\n", k);
                break;
            }
        }
    }
}

/* ---------------------------------------------------------------- quality */

/* Coverage of a white shape on black, from the green channel (6 bits). */
static double cover_at(int x, int y)
{
    return ((screen[y * W + x] >> 5) & 63) / 63.0;
}

typedef int (*inside_fn)(double x, double y, const double *g);

static int in_ring(double x, double y, const double *g)
{
    const double d = hypot(x - g[0], y - g[1]);
    return fabs(d - g[2]) <= g[3] / 2;
}

static int in_bar(double x, double y, const double *g) /* a segment g0,g1 -> g2,g3, width g4, butt ends */
{
    const double dx = g[2] - g[0], dy = g[3] - g[1], len = hypot(dx, dy);
    const double u = ((x - g[0]) * dx + (y - g[1]) * dy) / len, v = ((x - g[0]) * -dy + (y - g[1]) * dx) / len;
    return u >= 0 && u <= len && fabs(v) <= g[4] / 2;
}

/* The mean absolute coverage error over the pixels either touches, the worst pixel, and ink (drawn over true). */
static void compare(const char *what, inside_fn in, const double *g, double *mean, double *worst, double *ink)
{
    double err = 0, max = 0, drawn = 0, truth = 0;
    int n = 0;
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            int hits = 0;
            for (int sy = 0; sy < 16; sy++) {
                for (int sx = 0; sx < 16; sx++) {
                    hits += in(x + (sx + 0.5) / 16, y + (sy + 0.5) / 16, g);
                }
            }
            const double ref = hits / 256.0, got = cover_at(x, y);
            if (ref > 0 || got > 0) {
                const double e = fabs(ref - got);
                err += e;
                max = e > max ? e : max;
                n++;
            }
            drawn += got;
            truth += ref;
        }
    }
    *mean = n ? err / n : 0;
    *worst = max;
    *ink = truth > 0 ? drawn / truth : 0;
    (void)what;
}

static void quality(void)
{
    static jim_point pts[512];
    printf("| shape | today: mean error, worst, ink | new: mean error, worst, ink |\n|---|---|---|\n");
    const double radii[] = { 3, 6, 12, 24, 48 };
    for (unsigned i = 0; i < 5; i++) {
        const double r = radii[i], w = 1.5, g[4] = { 160.37, 80.21, r, w };
        /* the circle as the parser makes it: four cubics */
        char text[256];
        snprintf(text, sizeof text,
                 "<svg viewBox=\"0 0 320 160\"><circle fill=\"none\" stroke=\"#FFFFFF\" stroke-width=\"%.2f\" "
                 "cx=\"%.2f\" cy=\"%.2f\" r=\"%.2f\"/></svg>",
                 w, g[0], g[1], r);
        svgp_scene s;
        parse(&s, text, strlen(text));
        double m0, w0, i0, m1, w1, i1;
        clear();
        draw_today(&s);
        compare("today", in_ring, g, &m0, &w0, &i0);
        clear();
        svgp_draw(&raster, &canvas, &s);
        compare("new", in_ring, g, &m1, &w1, &i1);
        printf("| circle r %.0f, 1.5 px | %.3f, %.2f, %.3f | %.3f, %.2f, %.3f |\n", r, m0, w0, i0, m1, w1, i1);
        (void)pts;
    }
    const double angles[] = { 0, 10, 22.5, 30, 45, 60, 80 };
    const double widths[] = { 0.8, 1.5, 3 };
    for (unsigned wi = 0; wi < 3; wi++) {
        for (unsigned i = 0; i < 7; i++) {
            const double a = angles[i] * M_PI / 180, w = widths[wi];
            const double g[5] = { 100.3, 80.4, 100.3 + 60 * cos(a), 80.4 - 60 * sin(a), w };
            double m0, w0, i0, m1, w1, i1;
            clear();
            jim_line(&canvas, (int)lround(g[0] * 16), (int)lround(g[1] * 16), (int)lround(g[2] * 16),
                     (int)lround(g[3] * 16), (int)lround(w * 16), JIM_WHITE, 256);
            compare("today", in_bar, g, &m0, &w0, &i0);
            clear();
            const int16_t path[] = { SVGP_MOVE, (int16_t)lround(g[0] * 16), (int16_t)lround(g[1] * 16), SVGP_LINE,
                                     (int16_t)lround(g[2] * 16), (int16_t)lround(g[3] * 16), SVGP_END };
            svgp_stroke_path(&raster, &canvas, path, (int)lround(w * 16), SVGP_BUTT, SVGP_MITER, JIM_WHITE, 256);
            compare("new", in_bar, g, &m1, &w1, &i1);
            printf("| line %.1f px at %.1f deg | %.3f, %.2f, %.3f | %.3f, %.2f, %.3f |\n", w, angles[i], m0, w0, i0, m1,
                   w1, i1);
        }
    }
}

/* ---------------------------------------------------------------- emit (option B) */

static void emit(const char *name)
{
    for (unsigned i = 0; i < sizeof arts / sizeof arts[0]; i++) {
        if (strcmp(arts[i].name, name)) {
            continue;
        }
        svgp_scene s;
        const int e = parse(&s, arts[i].text, strlen(arts[i].text));
        if (e) {
            fprintf(stderr, "%s: error %d\n", name, e);
            exit(1);
        }
        printf("/* Generated: bench/svg/host emit %s (the art as option B ships it). Don't edit. */\n", name);
        printf("static const int16_t scene_%s_words[%u] = {", name, s.used);
        for (unsigned k = 0; k < s.used; k++) {
            printf("%s%d,", k % 16 ? " " : "\n    ", s.words[k]);
        }
        printf("\n};\nstatic const char scene_%s_names[%u] = {", name, s.names_used ? s.names_used : 1);
        for (unsigned k = 0; k < s.names_used; k++) {
            printf("%s%d,", k % 20 ? " " : "\n    ", s.names[k]);
        }
        printf("%s\n};\nstatic const svgp_shape scene_%s_shapes[%u] = {\n", s.names_used ? "" : "0", name, s.count);
        for (unsigned k = 0; k < s.count; k++) {
            const svgp_shape *h = &s.shapes[k];
            printf("    { %u, %u, %u, 0x%04X, 0x%04X, %u, %u, %u, %u, %u, %u, %u, { %d, %d, %d, %d }, 0, 0, 0, 0, 0, 0 },\n",
                   h->path, h->id, h->group, h->fill, h->stroke, h->width, h->has_fill, h->has_stroke, h->cap, h->join,
                   h->hidden, h->alpha, h->box[0], h->box[1], h->box[2], h->box[3]);
        }
        printf("};\n");
        return;
    }
    fprintf(stderr, "no art %s\n", name);
    exit(1);
}

/* ---------------------------------------------------------------- fuzz */

static uint32_t seed = 1;
static uint32_t rnd(void)
{
    seed = seed * 1664525u + 1013904223u;
    return seed >> 8;
}

static void fuzz(long n)
{
    const size_t len = strlen(art_portrait);
    char *buf = malloc(len + 64);
    long errors[8] = { 0 };
    for (long i = 0; i < n; i++) {
        size_t m = len;
        memcpy(buf, art_portrait, len);
        const int edits = 1 + (int)(rnd() % 8);
        for (int e = 0; e < edits && m > 1; e++) {
            const size_t at = rnd() % m;
            switch (rnd() % 5) {
            case 0: buf[at] = (char)rnd(); break;                                     /* any byte */
            case 1: buf[at] = "<>/=\"'-.0123456789eEMmCcZzLl #,"[rnd() % 31]; break; /* a meaningful one */
            case 2: m = at; break;                                                    /* cut short */
            case 3: memmove(buf + at, buf + at + 1, m - at - 1); m--; break;          /* one gone */
            default: { /* a number made huge or odd */
                static const char *const odd[] = { "99999999", "-1e9", "1e-30", ".", "-", "1e", "0.000001", "2047.9999" };
                const char *o = odd[rnd() % 8];
                const size_t k = strlen(o);
                if (at + k < m) {
                    memcpy(buf + at, o, k);
                }
            }
            }
        }
        svgp_scene s;
        const int r = parse(&s, buf, m);
        errors[r & 7]++;
        clear();
        svgp_draw(&raster, &canvas, &s);
        /* moved and turned by id too */
        for (unsigned k = 0; k < s.count; k++) {
            s.shapes[k].dx = (int16_t)(rnd() % 4000) - 2000;
            s.shapes[k].cos = (int16_t)(rnd() % 65536 - 32768);
            s.shapes[k].sin = (int16_t)(rnd() % 65536 - 32768);
            svgp_update_box(&s, &s.shapes[k]);
        }
        svgp_draw(&raster, &canvas, &s);
    }
    printf("fuzz: %ld files: ok %ld, syntax %ld, full %ld, unsupported %ld, depth %ld\n", n, errors[0], errors[1],
           errors[2], errors[3], errors[4]);
    free(buf);
}

int main(int argc, char **argv)
{
    if (argc >= 3 && !strcmp(argv[1], "render")) {
        render(argv[2]);
    } else if (argc >= 2 && !strcmp(argv[1], "quality")) {
        quality();
    } else if (argc >= 3 && !strcmp(argv[1], "emit")) {
        emit(argv[2]);
    } else if (argc >= 3 && !strcmp(argv[1], "fuzz")) {
        fuzz(atol(argv[2]));
    } else {
        fprintf(stderr, "usage: host render DIR | quality | emit NAME | fuzz N\n");
        return 2;
    }
    return 0;
}
