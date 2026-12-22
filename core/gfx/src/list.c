/*
 * A frame as a list of drawing calls (jim/gfx.h, issue #31, E164). Each call is a run of 16-bit words:
 * the kind, how many words, the rows it can touch (so a canvas that holds none of them skips it with two
 * comparisons), then what the call was given. A canvas narrower than the screen (a module's own clip) is written as
 * a call of its own when it changes.
 */
#include "list.h"

#include "jim/gfx_work.h"

#include <stddef.h>

enum { L_CLIP = 1, L_FILL, L_TEXT, L_IMAGE, L_PATH, L_RUNS, L_ROWS, L_COLS };
enum { W_KIND, W_WORDS, W_Y0, W_Y1, W_HEAD };
typedef uint32_t __attribute__((may_alias)) list_pair; /* two of a list's words */
#define PTR_WORDS ((sizeof(void *) + 1u) / 2u)
/* Once a frame or a test's (E201): out of L1 on the unit (.text.unlikely, op1.ld), through the instruction cache */
#define LIST_COLD __attribute__((cold))
/* E389: beside the cold code on the unit, but compiled for speed (`cold` compiles for size) */
#if defined(__bfin__)
#define LIST_SDRAM __attribute__((section(".text.unlikely.jim_list")))
#else
#define LIST_SDRAM
#endif

/* Room for a call of `words` words, rounded up to a 32-bit word (the spare one 0), so a list is copied and summed two
 * words at a time. */
static uint16_t *take(jim_list *l, int kind, uint32_t words, int y0, int y1)
{
    words = (words + 1u) & ~1u;
    if (l->overflow || l->used + words > l->max) {
        l->overflow = 1;
        return 0;
    }
    uint16_t *w = l->words + l->used;
    l->used += words;
    l->calls++;
    w[words - 1u] = 0;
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
    uint16_t *w = take(l, L_CLIP, W_HEAD + 4u, -32768, 32767); /* every strip reads it (E201: rows first, below) */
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
    const uint32_t odd = ((uintptr_t)words >> 1) & 1u; /* a list begins on a 32-bit word (take) */
    list->words = words + odd;
    list->max = max_words > odd ? max_words - odd : 0u;
    list->used = 0;
    list->open = 0;
    list->overflow = 0;
    list->calls = 0;
    list->clip = (jim_rect){ 0, 0, width, height };
    return (jim_canvas){ 0, width, height, width, 0, 0, list };
}

/* A fill a row high or a column wide: two words (its span) of an L_ROWS or L_COLS call, its row or column the one after
 * the last's, of one colour; a call of its own when it follows none such. A shape's inside (jim_fill_path_solid), a
 * waveform and a wall under a slope are such fills, most of a frame's. */
static void span_fill(jim_list *l, int kind, int at, int from, int to, jim_rgb565 colour)
{
    uint16_t *w = l->words + l->open;
    if (l->open + 6u < l->used && l->open + w[W_WORDS] == l->used && w[W_KIND] == kind && w[W_HEAD + 1] == colour &&
        (int16_t)w[W_HEAD] + (int)((w[W_WORDS] - W_HEAD - 2u) >> 1) == at && l->used + 2u <= l->max &&
        w[W_WORDS] < 4096u) {
        uint16_t *const s = l->words + l->used;
        l->used += 2u;
        w[W_WORDS] = (uint16_t)(w[W_WORDS] + 2u);
        s[0] = (uint16_t)from;
        s[1] = (uint16_t)to;
        if (kind == L_ROWS) {
            w[W_Y1] = (uint16_t)(at + 1);
        } else {
            w[W_Y0] = from < (int16_t)w[W_Y0] ? (uint16_t)from : w[W_Y0];
            w[W_Y1] = to > (int16_t)w[W_Y1] ? (uint16_t)to : w[W_Y1];
        }
        return;
    }
    l->open = l->used;
    w = take(l, kind, W_HEAD + 4u, kind == L_ROWS ? at : from, kind == L_ROWS ? at + 1 : to);
    if (w) {
        w[0] = (uint16_t)at;
        w[1] = colour;
        w[2] = (uint16_t)from;
        w[3] = (uint16_t)to;
    }
}

void jim_list_fill(const jim_canvas *c, int x0, int y0, int x1, int y1, jim_rgb565 colour)
{
    if (x0 >= x1 || y0 >= y1) {
        return;
    }
    if (y1 - y0 == 1) { /* clipped already: no clip call needed, here or below */
        span_fill(c->list, L_ROWS, y0, x0, x1, colour);
        return;
    }
    if (x1 - x0 == 1) {
        span_fill(c->list, L_COLS, x0, y0, y1, colour);
        return;
    }
    uint16_t *w = take(c->list, L_FILL, W_HEAD + 3u, y0, y1);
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
    const int end = n ? x + jim_text_width(scale, s) + scale : x;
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
        to[n + 1u - (n & 1u)] = 0; /* the last word's spare byte (n even) too: the same text, the same words (E199) */
    }
    return end;
}

/* A path: its style (width 0: a fill), its box, then its words. */
void jim_list_path(const jim_canvas *c, const jim_path *p, const jim_style *s, jim_rgb565 colour, int alpha, int y0,
                   int y1)
{
    if (p->used > 60000) {
        return;
    }
    clip(c);
    uint16_t *w = take(c->list, L_PATH, W_HEAD + 10u + (uint32_t)p->used, y0, y1);
    if (w) {
        w[0] = (uint16_t)(s ? s->width : 0);
        w[1] = (uint16_t)(s ? s->cap : 0);
        w[2] = (uint16_t)(s ? s->join : 0);
        w[3] = colour;
        w[4] = (uint16_t)alpha;
        for (int i = 0; i < 4; i++) {
            w[5 + i] = (uint16_t)p->box[i];
        }
        w[9] = (uint16_t)p->used;
        for (int i = 0; i < p->used; i++) {
            w[10 + i] = (uint16_t)p->words[i];
        }
    }
}

/* A thin stroke: its colour, alpha and columns, then its runs as they come: the call grows with each. */
int jim_list_runs_begin(const jim_canvas *c, jim_rgb565 colour, int alpha, int x0, int x1)
{
    clip(c);
    jim_list *l = c->list;
    const uint32_t at = l->used;
    uint16_t *w = take(l, L_RUNS, W_HEAD + 4u, 32767, -32768); /* no rows yet: its runs' (jim_list_run) */
    if (!w) {
        return 0;
    }
    w[0] = colour;
    w[1] = (uint16_t)alpha;
    w[2] = (uint16_t)x0;
    w[3] = (uint16_t)x1;
    l->open = at;
    return 1;
}

/* A stroke's runs, RUNS a call: a strip passes over a part of the stroke that isn't in it with one test, not one a run
 * (read from SDRAM: a cache miss each). */
#define RUNS 16u
uint16_t *jim_list_run(const jim_canvas *c, int y0, int y1)
{
    jim_list *l = c->list;
    uint16_t *head = l->words + l->open;
    if (!l->overflow && head[W_WORDS] >= W_HEAD + 4u + RUNS * JIM_RUN_WORDS &&
        !jim_list_runs_begin(c, head[W_HEAD], (int16_t)head[W_HEAD + 1], (int16_t)head[W_HEAD + 2],
                             (int16_t)head[W_HEAD + 3])) {
        return 0;
    }
    head = l->words + l->open;
    if (l->overflow || l->used + JIM_RUN_WORDS > l->max) {
        l->overflow = 1;
        return 0;
    }
    head[W_Y0] = y0 < (int16_t)head[W_Y0] ? (uint16_t)y0 : head[W_Y0];
    head[W_Y1] = y1 > (int16_t)head[W_Y1] ? (uint16_t)y1 : head[W_Y1];
    uint16_t *w = l->words + l->used;
    l->used += JIM_RUN_WORDS;
    head[W_WORDS] = (uint16_t)(head[W_WORDS] + JIM_RUN_WORDS);
    return w;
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

/* A call's words mixed into `sum`, two at a time: FNV-1a as the blocks' checksums (hal_op1.c), the halves swapped each
 * step so a change in a pair's top bit reaches the rest. */
static inline __attribute__((always_inline)) uint32_t mix(uint32_t sum, uint32_t v)
{
    return ((sum << 16 | sum >> 16) ^ v) * 0x01000193u;
}

static inline __attribute__((always_inline)) uint32_t mix_call(uint32_t sum, const uint16_t *w, uint32_t words)
{
    const list_pair *p = (const list_pair *)(const void *)w;
    for (uint32_t n = words >> 1; n; n--) {
        sum = mix(sum, *p++);
    }
    return sum;
}

LIST_SDRAM void jim_list_bands_make(const jim_list *list, jim_list_bands *out, int band_h, int bands)
{
    bands = bands < 0 ? 0 : bands > JIM_LIST_BANDS ? JIM_LIST_BANDS : bands;
    jim_list_sums *const s = &out->sums;
    s->band_h = band_h;
    s->bands = bands;
    for (int b = 0; b < JIM_LIST_BANDS; b++) {
        s->count[b] = JIM_LIST_BAND_CALLS + 1u;
        s->sum[b] = 0;
    }
    s->unknown = ~0u;
    /* a band from a row by a multiply: exact for rows under 65536 / band_h, which all of them are for band_h <= 64 */
    if (list->overflow || band_h <= 0 || band_h > 64) {
        return; /* overflowed: never the same */
    }
    const int32_t recip = (65536 + band_h - 1) / band_h, last = bands * band_h - 1;
    const uint16_t *const start = list->words, *const end = start + list->used;
    uint16_t count[JIM_LIST_BANDS] = { 0 }, clip = 0xFFFFu;
    uint32_t unknown = 0, clip_sum = 0;
    for (const uint16_t *w = start; w < end; w += w[W_WORDS]) {
        const uint32_t words = w[W_WORDS];
        if (words < W_HEAD || words > (uint32_t)(end - w)) {
            return; /* not a list's words: nothing is the same */
        }
        if (w[W_KIND] == L_CLIP) {
            clip = (uint16_t)(w - start);
            clip_sum = mix_call(0, w, words);
            continue;
        }
        /* the bands of its rows y0..y1-1 (jim_list_play's test: y1 > top, y0 < bottom) */
        int y0 = (int16_t)w[W_Y0], y1 = (int16_t)w[W_Y1] - 1;
        if (y1 < 0 || y0 > last || y1 < y0) {
            continue;
        }
        y0 = y0 < 0 ? 0 : y0;
        y1 = y1 > last ? last : y1;
        const uint32_t sum = mix_call(clip_sum, w, words);
        for (int b = (int)((y0 * recip) >> 16), b1 = (int)((y1 * recip) >> 16); b <= b1; b++) {
            const uint32_t n = count[b];
            if (n < JIM_LIST_BAND_CALLS) {
                out->call[b][n] = (uint16_t)(w - start);
                out->clip[b][n] = clip;
            }
            count[b] = (uint16_t)(n + 1u);
            s->sum[b] = mix(s->sum[b], sum);
            if (w[W_KIND] == L_IMAGE) { /* its pixels are read through a pointer when played: they may have changed */
                unknown |= 1u << b;
            }
        }
    }
    for (int b = 0; b < bands; b++) {
        s->count[b] = count[b];
    }
    s->unknown = unknown;
}

LIST_COLD int jim_list_band_same(const jim_list_sums *a, const jim_list_sums *b, int band)
{
    return band >= 0 && band < a->bands && band < b->bands && a->band_h == b->band_h &&
           !((a->unknown | b->unknown) >> band & 1u) && a->count[band] == b->count[band] &&
           a->sum[band] == b->sum[band];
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

/* An L_ROWS call into the canvas: each row's span. */
static void play_rows(const uint16_t *w, const jim_canvas *c)
{
    const uint16_t *a = w + W_HEAD;
    const jim_rgb565 colour = a[1];
    const uint32_t two = (uint32_t)colour | (uint32_t)colour << 16;
    const int cx0 = c->x0, cx1 = c->x0 + c->width, at = (int16_t)w[W_Y0];
    const int y0 = at < c->y0 ? c->y0 : at;
    const int y1 = (int16_t)w[W_Y1] > c->y0 + c->height ? c->y0 + c->height : (int16_t)w[W_Y1];
    jim_rgb565 *row = c->pixels + (y0 - c->y0) * c->stride - cx0;
    const int16_t *s = (const int16_t *)a + 2 + 2 * (y0 - at);
    for (int n = y1 - y0; n > 0; n--, row += c->stride, s += 2) {
        const int x0 = s[0] < cx0 ? cx0 : s[0], x1 = s[1] > cx1 ? cx1 : s[1];
        if (x0 >= x1) {
            continue;
        }
        jim_rgb565 *p = row + x0;
        int k = x1 - x0;
        if ((uintptr_t)p & 2u) {
            *p++ = colour;
            k--;
        }
        list_pair *q = (list_pair *)(void *)p;
        for (int m = k >> 1; m > 0; m--) {
            *q++ = two;
        }
        if (k & 1) {
            *(jim_rgb565 *)(void *)q = colour;
        }
    }
}

/* An L_COLS call: each column's span. */
static void play_cols(const uint16_t *w, const jim_canvas *c)
{
    const uint16_t *a = w + W_HEAD;
    const jim_rgb565 colour = a[1];
    const int cy0 = c->y0, cy1 = c->y0 + c->height, stride = c->stride;
    int x = (int16_t)a[0], n = (int)((w[W_WORDS] - W_HEAD - 2u) >> 1);
    const int16_t *s = (const int16_t *)a + 2;
    if (x < c->x0) {
        n -= c->x0 - x;
        s += 2 * (c->x0 - x);
        x = c->x0;
    }
    n = x + n > c->x0 + c->width ? c->x0 + c->width - x : n;
    jim_rgb565 *col = c->pixels + (x - c->x0);
    for (; n > 0; n--, col++, s += 2) {
        const int y0 = s[0] < cy0 ? cy0 : s[0], y1 = s[1] > cy1 ? cy1 : s[1];
        if (y0 >= y1) {
            continue;
        }
        jim_rgb565 *p = col + (y0 - cy0) * stride;
        for (int m = y1 - y0; m > 0; m--, p += stride) {
            *p = colour;
        }
    }
}

/* One drawing call (`w`: its first word; not a clip) into the canvas `c`, in its clip `now`. 0: not a call's kind.
 * Inlined in both players (E389: as a function of its own it cost the walk 48 cycles a call played). */
static inline __attribute__((always_inline)) int play_call(const uint16_t *w, const jim_canvas *c,
                                                           const jim_canvas *now)
{
    const int y0 = (int16_t)w[W_Y0], y1 = (int16_t)w[W_Y1], kind = w[W_KIND];
    const uint16_t *a = w + W_HEAD;
    /* Tests, not a switch (the compiler makes a switch of tests in a row, too): a switch's table is 28 bytes of L1's
     * constants a player. A fill first, a frame's most; then the kinds in two halves. */
    if (kind == L_FILL) {
        jim_fill(c, (int16_t)a[0], y0, (int16_t)a[1], y1, a[2]); /* clipped to its canvas when written */
        return 1;
    }
    if (kind >= L_ROWS) {
        if (kind > L_COLS) {
            return 0;
        }
        if (kind == L_ROWS) { /* clipped to its canvas when written, too */
            play_rows(w, c);
        } else {
            play_cols(w, c);
        }
        return 1;
    }
    if (kind >= L_PATH) {
        if (kind == L_RUNS) {
            /* E389: its runs counted by a multiply ((n * 52429) >> 19 is n / 10 for every n a call's 16 bits hold),
             * not libgcc's division a call a strip; fewer words than a call's own: none, as the division gave */
            _Static_assert(JIM_RUN_WORDS == 10, "the multiply below divides by ten");
            const uint32_t words = w[W_WORDS];
            jim_path_runs(now, a[0], (int16_t)a[1], (int16_t)a[2], y0, (int16_t)a[3], y1, a + 4,
                          words > W_HEAD + 4u ? (int)(((words - W_HEAD - 4u) * 52429u) >> 19) : 0);
            return 1;
        }
        jim_path p = { .words = (int16_t *)(uintptr_t)(a + 10), .used = a[9] };
        p.max = p.used;
        for (int i = 0; i < 4; i++) {
            p.box[i] = (int16_t)a[5 + i];
        }
        if (a[0]) {
            const jim_style s = { (int16_t)a[0], a[1], a[2], a[3], (int16_t)a[4] };
            jim_stroke(now, &p, &s);
        } else {
            jim_fill_path(now, &p, a[3], (int16_t)a[4]);
        }
        return 1;
    }
    if (kind == L_TEXT) {
        (void)jim_text(now, (int16_t)a[0], (int16_t)a[1], a[2], (const char *)(a + 4), a[3]);
        return 1;
    }
    if (kind != L_IMAGE) {
        return 0;
    }
    const jim_rgb565 *pixels;
    for (size_t i = 0; i < sizeof pixels; i++) {
        ((unsigned char *)&pixels)[i] = ((const unsigned char *)(a + 5))[i];
    }
    const int x = (int16_t)a[3], y = (int16_t)a[4];
    jim_image(c, pixels + (y0 - y) * (int)a[2] + ((int16_t)a[0] - x), a[2], (int16_t)a[0], y0,
              (int16_t)a[1] - (int16_t)a[0], y1 - y0);
    return 1;
}

LIST_SDRAM void jim_list_play(const jim_list *list, const jim_canvas *c)
{
    if (list->overflow) {
        return;
    }
    jim_canvas now = *c;
    now.list = 0;
    const int top = c->y0, bottom = c->y0 + c->height;
    const uint16_t *w = list->words, *const end = w + list->used;
    for (; w < end; w += w[W_WORDS]) {
        /* E201: the rows first, the one test most calls end at (a clip's rows are all of them) */
        if ((int16_t)w[W_Y1] <= top || (int16_t)w[W_Y0] >= bottom) {
            continue;
        }
        if (w[W_KIND] == L_CLIP) {
            const uint16_t *a = w + W_HEAD;
            now = narrowed(c, (jim_rect){ (int16_t)a[0], (int16_t)a[1], (int16_t)a[2], (int16_t)a[3] });
            now.list = 0;
            continue;
        }
        if (now.height <= 0 || now.width <= 0) {
            continue;
        }
        if (!play_call(w, c, &now)) {
            return;
        }
    }
}

/* E389: a strip's calls from the index, not from a walk of every call's header. Out of L1 on the unit (L1 has no
 * room for a second player; compiled for size, as `cold` would have it, 1,500 fills cost 3 % more); the drawing it
 * calls is where it was. */
LIST_SDRAM void jim_list_play_band(const jim_list *list, const jim_list_bands *bands, int band, const jim_canvas *c)
{
    const int top = c->y0, bottom = c->y0 + c->height;
    if (band < 0 || band >= bands->sums.bands || bands->sums.count[band] > JIM_LIST_BAND_CALLS ||
        top < band * bands->sums.band_h || bottom > (band + 1) * bands->sums.band_h || list->overflow || list->used > 65535u) {
        jim_list_play(list, c); /* no index of these rows: the walk */
        return;
    }
    jim_canvas now = *c;
    now.list = 0;
    const uint16_t *const call = bands->call[band], *const clip = bands->clip[band];
    uint16_t in = 0xFFFFu; /* the clip `now` is: none yet, the canvas's own */
    for (uint32_t i = 0, n = bands->sums.count[band]; i < n; i++) {
        const uint16_t *w = list->words + call[i];
        if ((int16_t)w[W_Y1] <= top || (int16_t)w[W_Y0] >= bottom) {
            continue; /* a canvas of fewer rows than the band's */
        }
        if (clip[i] != in) { /* the last clip written before the call: the one the walk would be in */
            in = clip[i];
            const uint16_t *a = list->words + in + W_HEAD;
            now = in == 0xFFFFu ? *c
                                : narrowed(c, (jim_rect){ (int16_t)a[0], (int16_t)a[1], (int16_t)a[2], (int16_t)a[3] });
            now.list = 0;
        }
        if (now.height <= 0 || now.width <= 0) {
            continue;
        }
        if (!play_call(w, c, &now)) {
            return;
        }
    }
}

/* ---- an isolated module's list (E234, ADR 0019; jim/gfx_work.h) ---- */

LIST_COLD int jim_list_clip_to(jim_list *l, jim_rect r)
{
    uint16_t *w = take(l, L_CLIP, W_HEAD + 4u, -32768, 32767);
    if (!w) {
        return -1;
    }
    w[0] = (uint16_t)r.x0;
    w[1] = (uint16_t)r.y0;
    w[2] = (uint16_t)r.x1;
    w[3] = (uint16_t)r.y1;
    l->clip = r;
    return 0;
}

static int clamp(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

/* [lo, hi) clamped to [a0, a1), at worst empty (hi == lo) */
static void span_in(uint16_t *lo, uint16_t *hi, int a0, int a1)
{
    const int l = clamp((int16_t)*lo, a0, a1);
    *lo = (uint16_t)l;
    *hi = (uint16_t)clamp((int16_t)*hi, l, a1);
}

/* One call another wrote, its `n` words (at least W_HEAD) where the writer can't reach them: made safe to play. */
static inline __attribute__((always_inline)) int check_call(uint16_t *w, uint32_t n, const jim_rect *a, jim_rect *clip,
                                                            int (*readable)(const void *p, uint32_t bytes))
{
    const uint32_t kind = w[W_KIND], args = n - W_HEAD;
    uint16_t *x = w + W_HEAD;
    if (n & 1u) {
        return -1;
    }
    if (kind == L_FILL) { /* played into the whole canvas: its own bounds clamped */
        if (args != 4u) {
            return -1;
        }
        span_in(&x[0], &x[1], a->x0, a->x1);
        span_in(&w[W_Y0], &w[W_Y1], a->y0, a->y1);
        return 0;
    }
    if (kind == L_ROWS || kind == L_COLS) { /* as a fill: each span clamped, one past the area's sides emptied */
        if (args < 4u) {
            return -1;
        }
        const int rows = kind == L_ROWS, lo = rows ? a->x0 : a->y0, hi = rows ? a->x1 : a->y1;
        const int from = rows ? a->y0 : a->x0, to = rows ? a->y1 : a->x1, count = (int)((args - 2u) >> 1);
        int at = (int16_t)x[0];
        if (rows ? at != (int16_t)w[W_Y0] || at + count != (int16_t)w[W_Y1] : 0) {
            return -1; /* a strip finds its rows' spans from these */
        }
        for (uint16_t *s = x + 2, *const end = w + n; s < end; s += 2, at++) {
            span_in(&s[0], &s[1], lo, at >= from && at < to ? hi : lo);
        }
        if (!rows) {
            span_in(&w[W_Y0], &w[W_Y1], lo, hi);
        }
        return 0;
    }
    if (kind == L_RUNS) { /* played in its clip, every run clamped to it as it is drawn (path.c's run_draw) */
        if (args < 4u || (args - 4u) % JIM_RUN_WORDS) {
            return -1;
        }
        x[1] = (uint16_t)clamp((int16_t)x[1], 0, 256); /* alpha */
        return 0;
    }
    if (kind == L_CLIP) {
        if (args != 4u) {
            return -1;
        }
        span_in(&x[0], &x[2], a->x0, a->x1);
        span_in(&x[1], &x[3], a->y0, a->y1);
        w[W_Y0] = (uint16_t)(int16_t)-32768;
        w[W_Y1] = 32767u;
        *clip = (jim_rect){ (int16_t)x[0], (int16_t)x[1], (int16_t)x[2], (int16_t)x[3] };
        return 0;
    }
    if (kind == L_TEXT) { /* played in its clip; its string must end inside the call */
        if (args < 5u) {
            return -1;
        }
        const char *t = (const char *)(x + 4), *const t_end = (const char *)(w + n);
        while (t < t_end && *t) {
            t++;
        }
        if (t == t_end) {
            return -1;
        }
        x[2] = x[2] > 64u ? 64u : x[2]; /* the scale: past the screen at 64 */
        return 0;
    }
    if (kind == L_PATH) { /* played in its clip: its words a path's, its box from them */
        if (args < 10u || x[9] > args - 10u) {
            return -1;
        }
        jim_path p = { .words = (int16_t *)(void *)(x + 10), .max = x[9], .used = x[9] };
        if (!jim_path_check(&p)) {
            return -1;
        }
        for (int i = 0; i < 4; i++) {
            x[5 + i] = (uint16_t)p.box[i];
        }
        x[4] = (uint16_t)clamp((int16_t)x[4], 0, 256); /* alpha */
        return 0;
    }
    if (kind != L_IMAGE || args < 5u + PTR_WORDS || args > 6u + PTR_WORDS) {
        return -1;
    }
    /* an image is played into the whole canvas, its pixels read then: clamped, and all it can read checked */
    const int ix = (int16_t)x[3], iy = (int16_t)x[4];
    span_in(&x[0], &x[1], a->x0 > ix ? a->x0 : ix, a->x1 > ix ? a->x1 : ix);
    span_in(&w[W_Y0], &w[W_Y1], a->y0 > iy ? a->y0 : iy, a->y1 > iy ? a->y1 : iy);
    const int x0 = (int16_t)x[0], x1 = (int16_t)x[1], y0 = (int16_t)w[W_Y0], y1 = (int16_t)w[W_Y1];
    if (x0 < x1 && y0 < y1) {
        const jim_rgb565 *pixels;
        for (size_t i = 0; i < sizeof pixels; i++) {
            ((unsigned char *)&pixels)[i] = ((const unsigned char *)(x + 5))[i];
        }
        const uint32_t stride = x[2], down = (uint32_t)(y0 - iy), across = (uint32_t)(x0 - ix);
        if (((uintptr_t)pixels & 1u) || down > 4096u || across > 4096u) {
            return -1;
        }
        /* rows y0..y1-1, columns x0..x1-1 of the picture whose top left is at (ix, iy) */
        const uint32_t first = down * stride + across;
        const uint32_t span = (uint32_t)(y1 - 1 - y0) * stride + (uint32_t)(x1 - x0);
        if (!readable((const void *)(pixels + first), span * 2u)) {
            return -1;
        }
    }
    return 0;
}

/* `used` words of calls at `from`, each copied to `to` (the same place: checked where it is) and checked there: one
 * walk, each call checked while it is still in the cache. The calls, or -1. */
static LIST_SDRAM int32_t check_calls(uint16_t *to, const uint16_t *from, uint32_t used, jim_rect a, jim_rect *clip,
                                      int (*readable)(const void *p, uint32_t bytes))
{
    a.x1 = a.x1 < a.x0 ? a.x0 : a.x1;
    a.y1 = a.y1 < a.y0 ? a.y0 : a.y1;
    int32_t calls = 0;
    for (uint32_t at = 0; at < used; calls++) {
        const uint32_t n = used - at < W_HEAD ? 0u : from[at + W_WORDS]; /* the writer's: read once */
        if (n < W_HEAD || n > used - at || (!at && from[W_KIND] != L_CLIP)) {
            return -1;
        }
        uint16_t *const w = to + at;
        if (to != from) {
            list_pair *t = (list_pair *)(void *)w;
            const list_pair *f = (const list_pair *)(const void *)(from + at);
            for (uint32_t k = n >> 1; k; k--) {
                *t++ = *f++;
            }
            w[W_WORDS] = (uint16_t)n;
        }
        if (check_call(w, n, &a, clip, readable)) {
            return -1;
        }
        at += n;
    }
    return calls;
}

LIST_COLD int jim_list_check(jim_list *l, uint16_t *words, uint32_t max_words, jim_rect a,
                             int (*readable)(const void *p, uint32_t bytes))
{
    const uint32_t used = l->used; /* the writer's: read once, then the core's own numbers */
    l->words = words;
    l->max = max_words;
    l->used = used < max_words ? used : max_words;
    l->overflow = l->overflow != 0;
    l->open = 0;
    l->clip = a;
    const int32_t calls = check_calls(words, words, l->used, a, &l->clip, readable);
    l->calls = calls < 0 ? 0u : (uint32_t)calls;
    return calls < 0 ? -1 : 0;
}

LIST_COLD int jim_list_join(jim_list *to, const uint16_t *words, uint32_t used, jim_rect allowed,
                            int (*readable)(const void *p, uint32_t bytes))
{
    if (to->overflow || to->used > to->max || used > to->max - to->used) {
        to->overflow = 1;
        return -2;
    }
    jim_rect clip = allowed;
    const int32_t calls = check_calls(to->words + to->used, words, used, allowed, &clip, readable);
    if (calls < 0) {
        return -1;
    }
    to->used += used;
    to->calls += (uint32_t)calls;
    if (used) {
        to->clip = clip; /* the last clip its calls set: the core's next call writes its own if it differs */
    }
    return 0;
}
