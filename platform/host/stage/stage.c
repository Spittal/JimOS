/* The stage (stage.h): the website's drawing of the unit (unit_shapes.c, from web/src/art/unit.ts) drawn in pixels,
 * its shapes by their distance fields: an outline's coverage is how far a pixel's centre lies within half the line's
 * width of the shape's edge, a fill's how far inside it, so lines are smooth at any scale. White lines on black, a held
 * control filled white at 85 %, as the front page lights its keys (src/art/Unit.vue); each key's legend in JimOS's own
 * marks and font, in colour. Only what changes is drawn
 * again: a control's box, an encoder's, the screen's. */
#include "stage.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "unit_shapes.h"

#define MARGIN_MM 1.5f
#define LIT_ALPHA 0.85f
#define TURN_LIT_MS 150u /* an encoder lit after a turn, as the simulator's old drawing lit it */
#define PRESS_LIT_MS 100u /* a key lit at least this long: a quick tap's press and release often come together */
#define DETENT_DEGREES 15.0f
#define FRAMELESS_SCALE 4
#define WHITE 0xFFFFFFu

typedef struct {
    int x0, y0, x1, y1;
} box;

typedef struct {
    int held;
    int detents;
    uint32_t turned_at;
    int turned; /* a turn seen: turned_at is valid */
    uint32_t pressed_at;
    int pressed; /* a press seen: pressed_at is valid */
    int lit;    /* as last drawn */
    box area;   /* the lit shape's box and its mark's */
} control_state;

struct stage {
    stage_view view;
    int w, h;
    uint8_t *rgb;
    float k, ox, oy; /* a millimetre's pixels; where the drawing's origin is */
    int sx, sy, scale; /* the screen's place */
    uint8_t screen[320 * 160 * 3];
    control_state *controls;
    uint32_t now;
    box dirty;
    int any_dirty;
};

static box box_of(const stage *s, const stage_shape *sh, float pad_mm)
{
    float x0, y0, x1, y1;
    if (sh->kind == STAGE_RECT || sh->kind == STAGE_DOT) {
        x0 = sh->x, y0 = sh->y, x1 = sh->x + sh->w, y1 = sh->y + sh->h;
    } else {
        const float r = sh->r + (sh->kind == STAGE_MARK ? sh->width : 0);
        x0 = sh->x - r, y0 = sh->y - r, x1 = sh->x + r, y1 = sh->y + r;
    }
    pad_mm += 2.0f / s->k;
    box b = { (int)floorf(s->ox + (x0 - pad_mm) * s->k), (int)floorf(s->oy + (y0 - pad_mm) * s->k),
              (int)ceilf(s->ox + (x1 + pad_mm) * s->k), (int)ceilf(s->oy + (y1 + pad_mm) * s->k) };
    if (b.x0 < 0) {
        b.x0 = 0;
    }
    if (b.y0 < 0) {
        b.y0 = 0;
    }
    if (b.x1 > s->w) {
        b.x1 = s->w;
    }
    if (b.y1 > s->h) {
        b.y1 = s->h;
    }
    return b;
}

static box meet(box a, box b)
{
    box m = { a.x0 > b.x0 ? a.x0 : b.x0, a.y0 > b.y0 ? a.y0 : b.y0, a.x1 < b.x1 ? a.x1 : b.x1, a.y1 < b.y1 ? a.y1 : b.y1 };
    return m;
}

static box join(box a, box b)
{
    box j = { a.x0 < b.x0 ? a.x0 : b.x0, a.y0 < b.y0 ? a.y0 : b.y0, a.x1 > b.x1 ? a.x1 : b.x1, a.y1 > b.y1 ? a.y1 : b.y1 };
    return j;
}

static int empty(box b)
{
    return b.x0 >= b.x1 || b.y0 >= b.y1;
}

/* The signed distance, in millimetres, from (x, y) to a shape's edge: negative inside. A mark is its line's capsule. */
static float distance(const stage_shape *sh, float x, float y, float angle)
{
    if (sh->kind == STAGE_RING) {
        return hypotf(x - sh->x, y - sh->y) - sh->r;
    }
    if (sh->kind == STAGE_MARK) {
        const float a = angle * 3.14159265f / 180.0f, dx = cosf(a) * sh->r, dy = sinf(a) * sh->r;
        const float px = x - (sh->x - dx), py = y - (sh->y - dy), lx = 2 * dx, ly = 2 * dy;
        float t = (px * lx + py * ly) / (lx * lx + ly * ly);
        t = t < 0 ? 0 : t > 1 ? 1 : t;
        return hypotf(px - t * lx, py - t * ly) - sh->width / 2;
    }
    const float bx = sh->w / 2 - sh->r, by = sh->h / 2 - sh->r; /* a rect's, or a dot's (r 0) */
    const float qx = fabsf(x - (sh->x + sh->w / 2)) - bx, qy = fabsf(y - (sh->y + sh->h / 2)) - by;
    const float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0, in = qx > qy ? qx : qy;
    return hypotf(ox, oy) + (in < 0 ? in : 0) - sh->r;
}

/* A shape drawn over `clip`: its outline (half_px, half the line's width in pixels), or filled (half_px < 0), in
 * `colour` (0xRRGGBB) at `level`. */
static void draw(stage *s, const stage_shape *sh, box clip, float half_px, float level, float angle, uint32_t colour)
{
    const float to[3] = { (float)(colour >> 16 & 255), (float)(colour >> 8 & 255), (float)(colour & 255) };
    const box b = meet(clip, box_of(s, sh, sh->kind == STAGE_MARK ? 0 : half_px / s->k));
    for (int py = b.y0; py < b.y1; py++) {
        uint8_t *row = s->rgb + (size_t)py * s->w * 3;
        const float y = (py + 0.5f - s->oy) / s->k;
        for (int px = b.x0; px < b.x1; px++) {
            const float d = distance(sh, (px + 0.5f - s->ox) / s->k, y, angle) * s->k;
            float a = half_px < 0 ? 0.5f - d : half_px + 0.5f - fabsf(d);
            if (a <= 0) {
                continue;
            }
            a = (a > 1 ? 1 : a) * level;
            uint8_t *o = row + px * 3;
            for (int c = 0; c < 3; c++) {
                o[c] = (uint8_t)(o[c] + (to[c] - o[c]) * a + 0.5f);
            }
        }
    }
}

static float mark_angle(const stage *s, int mark)
{
    for (int i = 0; i < stage_control_count; i++) {
        if (stage_controls[i].mark == mark) {
            return stage_frame[mark].angle + s->controls[i].detents * DETENT_DEGREES;
        }
    }
    return stage_frame[mark].angle;
}

static void redraw(stage *s, box clip)
{
    clip = meet(clip, (box){ 0, 0, s->w, s->h });
    if (empty(clip)) {
        return;
    }
    for (int y = clip.y0; y < clip.y1; y++) {
        memset(s->rgb + ((size_t)y * s->w + clip.x0) * 3, 0, (size_t)(clip.x1 - clip.x0) * 3);
    }
    if (s->view == STAGE_VIEW_UNIT) {
        const float thin = stage_unit_shapes.thin * s->k / 2;
        for (int i = 0; i < stage_control_count; i++) {
            if (s->controls[i].lit) {
                draw(s, &stage_controls[i].lit, clip, -1, LIT_ALPHA, 0, WHITE);
            }
        }
        for (int i = 0; i < stage_frame_count; i++) {
            const stage_shape *sh = &stage_frame[i];
            if (sh->kind == STAGE_MARK) {
                draw(s, sh, clip, -1, 1, mark_angle(s, i), WHITE);
            } else {
                draw(s, sh, clip, sh->width > 0 ? sh->width * s->k / 2 : thin, 1, 0, WHITE);
            }
        }
        for (int i = 0; i < stage_control_count; i++) {
            const stage_control *c = &stage_controls[i];
            if (c->outline) {
                draw(s, &c->lit, clip, thin, 1, 0, WHITE);
            }
            for (int j = 0; j < c->inside_count; j++) {
                draw(s, &stage_insides[c->first_inside + j], clip, thin, 1, 0, WHITE);
            }
            for (int j = 0; j < c->legend_count; j++) { /* on a lit key a white legend turns black, to be seen */
                const stage_shape *d = &stage_legends[c->first_legend + j];
                draw(s, d, clip, -1, 1, 0, s->controls[i].lit && d->colour == WHITE ? 0 : d->colour);
            }
        }
    }
    const box screen = meet(clip, (box){ s->sx, s->sy, s->sx + 320 * s->scale, s->sy + 160 * s->scale });
    for (int y = screen.y0; y < screen.y1; y++) {
        const uint8_t *from = s->screen + (size_t)((y - s->sy) / s->scale) * 320 * 3;
        uint8_t *o = s->rgb + ((size_t)y * s->w + screen.x0) * 3;
        for (int x = screen.x0; x < screen.x1; x++, o += 3) {
            memcpy(o, from + ((x - s->sx) / s->scale) * 3, 3);
        }
    }
    s->dirty = s->any_dirty ? join(s->dirty, clip) : clip;
    s->any_dirty = 1;
}

stage *stage_new(stage_view view)
{
    stage *s = calloc(1, sizeof *s);
    if (!s) {
        return NULL;
    }
    s->view = view;
    if (view == STAGE_VIEW_SCREEN) {
        s->scale = FRAMELESS_SCALE;
        s->w = 320 * s->scale;
        s->h = 160 * s->scale;
    } else {
        /* The screen at 2x, its first pixel on even coordinates: a screen pixel is a 2 x 2 block, so a video's
         * half-resolution colour (4:2:0) lines up with it and stays sharp. */
        const stage_unit *u = &stage_unit_shapes;
        s->scale = 2;
        s->k = 320.0f * s->scale / u->display.w;
        const float dx = MARGIN_MM * s->k + u->display.x * s->k, dy = MARGIN_MM * s->k + u->display.y * s->k;
        s->sx = 2 * (int)ceilf(dx / 2);
        s->sy = 2 * (int)ceilf(dy / 2);
        s->ox = s->sx - u->display.x * s->k;
        s->oy = s->sy - u->display.y * s->k;
        s->w = 2 * (int)ceilf((s->ox + (u->width + MARGIN_MM) * s->k) / 2);
        s->h = 2 * (int)ceilf((s->oy + (u->depth + MARGIN_MM) * s->k) / 2);
    }
    s->rgb = calloc((size_t)s->w * s->h, 3);
    s->controls = calloc((size_t)stage_control_count, sizeof *s->controls);
    if (!s->rgb || !s->controls) {
        stage_free(s);
        return NULL;
    }
    if (view == STAGE_VIEW_UNIT) {
        for (int i = 0; i < stage_control_count; i++) {
            const stage_control *c = &stage_controls[i];
            s->controls[i].area = box_of(s, &c->lit, 0);
            if (c->mark >= 0) {
                s->controls[i].area = join(s->controls[i].area, box_of(s, &stage_frame[c->mark], 0));
            }
        }
    }
    redraw(s, (box){ 0, 0, s->w, s->h });
    return s;
}

void stage_free(stage *s)
{
    if (s) {
        free(s->rgb);
        free(s->controls);
        free(s);
    }
}

int stage_width(const stage *s)
{
    return s->w;
}

int stage_height(const stage *s)
{
    return s->h;
}

const uint8_t *stage_pixels(const stage *s)
{
    return s->rgb;
}

void stage_screen_rect(const stage *s, int *x, int *y, int *scale)
{
    *x = s->sx;
    *y = s->sy;
    *scale = s->scale;
}

static int control_named(const char *name, uint32_t n)
{
    for (int i = 0; i < stage_control_count; i++) {
        if (strlen(stage_controls[i].name) == n && !memcmp(stage_controls[i].name, name, n)) {
            return i;
        }
    }
    return -1;
}

/* Each control drawn again whose light or mark changed. */
static void settle(stage *s, int changed)
{
    if (s->view != STAGE_VIEW_UNIT) {
        return;
    }
    for (int i = 0; i < stage_control_count; i++) {
        control_state *c = &s->controls[i];
        const int lit = c->held || (c->turned && s->now - c->turned_at < TURN_LIT_MS) ||
                        (c->pressed && s->now - c->pressed_at < PRESS_LIT_MS);
        if (lit != c->lit || i == changed) {
            c->lit = lit;
            redraw(s, c->area);
        }
    }
}

void stage_time(stage *s, uint32_t time_ms)
{
    s->now = time_ms;
    settle(s, -1);
}

void stage_apply(stage *s, const stage_packet *p)
{
    s->now = p->time_ms;
    int changed = -1;
    if (!strcmp(p->tag, "JSCR") && p->size >= 4) {
        const int w = p->payload[0] | p->payload[1] << 8, h = p->payload[2] | p->payload[3] << 8;
        if (w == 320 && h == 160 && p->size >= 4u + 320u * 160u * 2u) {
            const uint8_t *in = p->payload + 4;
            for (int x = 0; x < 320; x++) {
                for (int y = 0; y < 160; y++, in += 2) {
                    const int v = in[0] | in[1] << 8, r = v >> 11, g = (v >> 5) & 63, b = v & 31;
                    uint8_t *o = s->screen + (y * 320 + x) * 3;
                    o[0] = (uint8_t)(r << 3 | r >> 2);
                    o[1] = (uint8_t)(g << 2 | g >> 4);
                    o[2] = (uint8_t)(b << 3 | b >> 2);
                }
            }
            redraw(s, (box){ s->sx, s->sy, s->sx + 320 * s->scale, s->sy + 160 * s->scale });
        }
    } else if (!strcmp(p->tag, "JKEY") && p->size > 2) {
        const int i = control_named((const char *)p->payload + 2, p->size - 2);
        if (i >= 0) {
            control_state *c = &s->controls[i];
            if (p->payload[0] == STAGE_DOWN) {
                c->held = 1;
                c->pressed = 1;
                c->pressed_at = p->time_ms;
            } else if (p->payload[0] == STAGE_UP) {
                c->held = 0;
            } else if (p->payload[0] == STAGE_TURN) {
                c->detents += (int8_t)p->payload[1];
                c->turned_at = p->time_ms;
                c->turned = 1;
                changed = i; /* its mark moved */
            }
        }
    }
    settle(s, changed);
}

int stage_dirty(stage *s, int *x0, int *y0, int *x1, int *y1)
{
    if (!s->any_dirty) {
        return 0;
    }
    *x0 = s->dirty.x0;
    *y0 = s->dirty.y0;
    *x1 = s->dirty.x1;
    *y1 = s->dirty.y1;
    s->any_dirty = 0;
    return 1;
}

const char *stage_hit(const stage *s, int x, int y)
{
    if (s->view != STAGE_VIEW_UNIT) {
        return NULL;
    }
    const float mx = (x + 0.5f - s->ox) / s->k, my = (y + 0.5f - s->oy) / s->k;
    for (int i = 0; i < stage_control_count; i++) {
        if (distance(&stage_controls[i].lit, mx, my, 0) <= 0) {
            return stage_controls[i].name;
        }
    }
    return NULL;
}
