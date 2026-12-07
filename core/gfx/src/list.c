/*
 * A frame as a list of drawing calls (jim/gfx.h, docs/plans/display.md, E164). Each call is a run of 16-bit words:
 * the kind, how many words, the rows it can touch (so a canvas that holds none of them skips it with two
 * comparisons), then what the call was given. A canvas narrower than the screen (a module's own clip) is written as
 * a call of its own when it changes.
 */
#include "list.h"

#include <stddef.h>

enum { L_CLIP = 1, L_FILL, L_TEXT, L_LINES, L_POLYGON, L_IMAGE, L_PATH };
enum { W_KIND, W_WORDS, W_Y0, W_Y1, W_HEAD };
#define PTR_WORDS ((sizeof(void *) + 1u) / 2u)

static uint16_t *take(jim_list *l, int kind, uint32_t words, int y0, int y1)
{
    if (l->overflow || l->used + words > l->max) {
        l->overflow = 1;
        return 0;
    }
    uint16_t *w = l->words + l->used;
    l->used += words;
    l->calls++;
    w[W_KIND] = (uint16_t)kind;
    w[W_WORDS] = (uint16_t)words;
    w[W_Y0] = (uint16_t)(int16_t)(y0 < -32768 ? -32768 : y0);
    w[W_Y1] = (uint16_t)(int16_t)(y1 > 32767 ? 32767 : y1);
    return w + W_HEAD;
}

/* The canvas's bounds, written when they aren't the last call's. */
static void clip(const jim_canvas *c)
{
    jim_list *l = c->list;
    const jim_rect r = { c->x0, c->y0, c->x0 + c->width, c->y0 + c->height };
    if (r.x0 == l->clip.x0 && r.y0 == l->clip.y0 && r.x1 == l->clip.x1 && r.y1 == l->clip.y1) {
        return;
    }
    uint16_t *w = take(l, L_CLIP, W_HEAD + 4u, r.y0, r.y1);
    if (w) {
        w[0] = (uint16_t)r.x0;
        w[1] = (uint16_t)r.y0;
        w[2] = (uint16_t)r.x1;
        w[3] = (uint16_t)r.y1;
        l->clip = r;
    }
}

jim_canvas jim_list_canvas(jim_list *list, uint16_t *words, uint32_t max_words, int width, int height)
{
    list->words = words;
    list->max = max_words;
    list->used = 0;
    list->overflow = 0;
    list->calls = 0;
    list->clip = (jim_rect){ 0, 0, width, height };
    return (jim_canvas){ 0, width, height, width, 0, 0, list };
}

void jim_list_fill(const jim_canvas *c, int x0, int y0, int x1, int y1, jim_rgb565 colour)
{
    if (x0 >= x1 || y0 >= y1) {
        return;
    }
    uint16_t *w = take(c->list, L_FILL, W_HEAD + 3u, y0, y1); /* clipped already: no clip call needed */
    if (w) {
        w[0] = (uint16_t)x0;
        w[1] = (uint16_t)x1;
        w[2] = colour;
    }
}

int jim_list_text(const jim_canvas *c, int x, int y, int scale, const char *s, jim_rgb565 colour, int outside)
{
    uint32_t n = 0;
    while (s[n]) {
        n++;
    }
    const int end = x + (int)n * JIM_GLYPH_ADVANCE * scale;
    if (!n || outside || x >= c->x0 + c->width || end <= c->x0) {
        return end;
    }
    clip(c);
    uint16_t *w = take(c->list, L_TEXT, W_HEAD + 4u + (n + 2u) / 2u, y, y + JIM_GLYPH_H * scale);
    if (w) {
        w[0] = (uint16_t)x;
        w[1] = (uint16_t)y;
        w[2] = (uint16_t)scale;
        w[3] = colour;
        char *to = (char *)(w + 4);
        for (uint32_t i = 0; i <= n; i++) {
            to[i] = s[i];
        }
    }
    return end;
}

void jim_list_points(const jim_canvas *c, const jim_point *points, int count, int closed, int width,
                     jim_rgb565 colour, int alpha)
{
    int top = points[0].y, bottom = points[0].y;
    for (int i = 1; i < count; i++) {
        top = points[i].y < top ? points[i].y : top;
        bottom = points[i].y > bottom ? points[i].y : bottom;
    }
    const int y0 = (top - width) / JIM_SUB - 1, y1 = (bottom + width) / JIM_SUB + 2;
    if (y1 <= c->y0 || y0 >= c->y0 + c->height || count > 4000) {
        return;
    }
    clip(c);
    uint16_t *w = take(c->list, width ? L_LINES : L_POLYGON, W_HEAD + 5u + 2u * (uint32_t)count, y0, y1);
    if (w) {
        w[0] = (uint16_t)count;
        w[1] = (uint16_t)closed;
        w[2] = (uint16_t)width;
        w[3] = colour;
        w[4] = (uint16_t)alpha;
        jim_point *to = (jim_point *)(w + 5);
        for (int i = 0; i < count; i++) {
            to[i] = points[i];
        }
    }
}

/* A path: its style (width 0: a fill), its box, then its words. */
void jim_list_path(const jim_canvas *c, const jim_path *p, const jim_style *s, jim_rgb565 colour, int alpha, int y0,
                   int y1)
{
    if (p->used > 60000) {
        return;
    }
    clip(c);
    uint16_t *w = take(c->list, L_PATH, W_HEAD + 9u + (uint32_t)p->used, y0, y1);
    if (w) {
        w[0] = (uint16_t)(s ? s->width : 0);
        w[1] = (uint16_t)(s ? s->cap : 0);
        w[2] = (uint16_t)(s ? s->join : 0);
        w[3] = colour;
        w[4] = (uint16_t)alpha;
        for (int i = 0; i < 4; i++) {
            w[5 + i] = (uint16_t)p->box[i];
        }
        for (int i = 0; i < p->used; i++) {
            w[9 + i] = (uint16_t)p->words[i];
        }
    }
}

void jim_image(const jim_canvas *c, const jim_rgb565 *pixels, int stride, int x, int y, int w, int h)
{
    int x0 = x < c->x0 ? c->x0 : x, y0 = y < c->y0 ? c->y0 : y;
    const int x1 = x + w > c->x0 + c->width ? c->x0 + c->width : x + w;
    const int y1 = y + h > c->y0 + c->height ? c->y0 + c->height : y + h;
    if (x0 >= x1 || y0 >= y1) {
        return;
    }
    if (c->list) {
        uint16_t *to = take(c->list, L_IMAGE, W_HEAD + 5u + PTR_WORDS, y0, y1);
        if (to) {
            to[0] = (uint16_t)x0;
            to[1] = (uint16_t)x1;
            to[2] = (uint16_t)stride;
            to[3] = (uint16_t)x;
            to[4] = (uint16_t)y;
            for (size_t i = 0; i < sizeof pixels; i++) {
                ((unsigned char *)(to + 5))[i] = ((const unsigned char *)&pixels)[i];
            }
        }
        return;
    }
    for (int r = y0; r < y1; r++) {
        const jim_rgb565 *from = pixels + (r - y) * stride + (x0 - x);
        jim_rgb565 *to = c->pixels + (r - c->y0) * c->stride + (x0 - c->x0);
        int n = x1 - x0;
        if (!(((uintptr_t)from | (uintptr_t)to) & 3u)) { /* both on a word: two pixels a copy */
            const uint32_t *f = (const uint32_t *)(const void *)from;
            uint32_t *t = (uint32_t *)(void *)to;
            for (; n >= 2; n -= 2) {
                *t++ = *f++;
            }
            from = (const jim_rgb565 *)f;
            to = (jim_rgb565 *)t;
        }
        for (; n > 0; n--) {
            *to++ = *from++;
        }
    }
}

/* `c` narrowed to `r` (r is within the screen; c is a part of the screen). */
static jim_canvas narrowed(const jim_canvas *c, jim_rect r)
{
    jim_canvas n = *c;
    const int x0 = r.x0 > c->x0 ? r.x0 : c->x0, y0 = r.y0 > c->y0 ? r.y0 : c->y0;
    const int x1 = r.x1 < c->x0 + c->width ? r.x1 : c->x0 + c->width;
    const int y1 = r.y1 < c->y0 + c->height ? r.y1 : c->y0 + c->height;
    n.pixels = c->pixels + (y0 - c->y0) * c->stride + (x0 - c->x0);
    n.x0 = x0;
    n.y0 = y0;
    n.width = x1 > x0 ? x1 - x0 : 0;
    n.height = y1 > y0 ? y1 - y0 : 0;
    return n;
}

void jim_list_play(const jim_list *list, const jim_canvas *c)
{
    if (list->overflow) {
        return;
    }
    jim_canvas now = *c;
    now.list = 0;
    const int top = c->y0, bottom = c->y0 + c->height;
    const uint16_t *w = list->words, *const end = w + list->used;
    for (; w < end; w += w[W_WORDS]) {
        const uint16_t *a = w + W_HEAD;
        if (w[W_KIND] == L_CLIP) {
            now = narrowed(c, (jim_rect){ (int16_t)a[0], (int16_t)a[1], (int16_t)a[2], (int16_t)a[3] });
            now.list = 0;
            continue;
        }
        const int y0 = (int16_t)w[W_Y0], y1 = (int16_t)w[W_Y1];
        if (y1 <= top || y0 >= bottom || now.height <= 0 || now.width <= 0) {
            continue;
        }
        switch (w[W_KIND]) {
        case L_FILL:
            jim_fill(c, (int16_t)a[0], y0, (int16_t)a[1], y1, a[2]); /* clipped to its canvas when written */
            break;
        case L_TEXT:
            (void)jim_text(&now, (int16_t)a[0], (int16_t)a[1], a[2], (const char *)(a + 4), a[3]);
            break;
        case L_LINES: {
            const jim_point *p = (const jim_point *)(a + 5);
            if (a[0] == 2 && !a[1]) {
                jim_line(&now, p[0].x, p[0].y, p[1].x, p[1].y, a[2], a[3], a[4]);
            } else {
                jim_polyline(&now, p, a[0], a[1], a[2], a[3], a[4]);
            }
            break;
        }
        case L_POLYGON:
            jim_polygon(&now, (const jim_point *)(a + 5), a[0], a[3]);
            break;
        case L_IMAGE: {
            const jim_rgb565 *pixels;
            for (size_t i = 0; i < sizeof pixels; i++) {
                ((unsigned char *)&pixels)[i] = ((const unsigned char *)(a + 5))[i];
            }
            const int x = (int16_t)a[3], y = (int16_t)a[4];
            jim_image(c, pixels + (y0 - y) * (int)a[2] + ((int16_t)a[0] - x), a[2], (int16_t)a[0], y0,
                      (int16_t)a[1] - (int16_t)a[0], y1 - y0);
            break;
        }
        case L_PATH: {
            jim_path p = { .words = (int16_t *)(uintptr_t)(a + 9), .used = (int)w[W_WORDS] - W_HEAD - 9 };
            p.max = p.used;
            for (int i = 0; i < 4; i++) {
                p.box[i] = (int16_t)a[5 + i];
            }
            if (a[0]) {
                const jim_style s = { (int16_t)a[0], a[1], a[2], a[3], (int16_t)a[4] };
                jim_stroke(&now, &p, &s);
            } else {
                jim_fill_path(&now, &p, a[3], (int16_t)a[4]);
            }
            break;
        }
        default:
            return;
        }
    }
}
