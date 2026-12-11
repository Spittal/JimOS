/*
 * Isometric pictures: the look of Bricks and the stack page (docs/drawing.md, "Isometric"), for a module's own art.
 * A world seen from above at an angle, x running down to the right, y down to the left, z up:
 *
 *   screen x = x - y,  screen y = (x + y) / 2 - z        (JIM_SUB units, from the origin's screen point)
 *
 * so a square on the floor is a diamond twice as wide as high, and a circle of radius r an ellipse r * 1.41 by
 * r * 0.71. Solid things are lit from the left: a face is filled opaque in a faded tint of its part's colour
 * (drawing.md, style 4), the top the brightest (`glow` of 256), the left face 5/8 of it, the right 3/8, and outlined in
 * the colour itself. Fills are jim_fill_path_solid: their edges lie under the outline (drawing.md, speed 5). Draw back
 * to front: what is further from the eye (smaller x + y, then lower) first.
 *
 * Header only (static inline): nothing here is an export. One pen at a time, main loop only; its words are the
 * caller's, static (drawing.md, speed 8).
 */
#ifndef JIM_ISO_H
#define JIM_ISO_H

#include "jim/gfx.h"
#include "jim/path.h"

typedef struct jim_iso_pt {
    int x, y; /* on the screen, JIM_SUB units */
} jim_iso_pt;

typedef struct jim_iso {
    const jim_canvas *c;
    jim_path path;
    int16_t *words;
    int max;
    int ox, oy; /* the screen point of the world's origin */
} jim_iso;

/* A box: its back corner on its floor, its length along x and y, its height. */
typedef struct jim_iso_box {
    int x, y, z, lx, ly, h;
} jim_iso_box;

#define JIM_ISO_LEFT(glow) ((glow) * 5 / 8)  /* a face toward the left, lit */
#define JIM_ISO_RIGHT(glow) ((glow) * 3 / 8) /* a face toward the right, in shade */

static inline jim_iso_pt jim_iso_at(const jim_iso *s, int x, int y, int z)
{
    return (jim_iso_pt){ s->ox + x - y, s->oy + ((x + y) >> 1) - z };
}

/* A colour at alpha/256 of itself over black. */
static inline jim_rgb565 jim_iso_tint(jim_rgb565 colour, int alpha)
{
    jim_rgb565 c = JIM_BLACK;
    jim_blend(&c, colour, alpha > 256 ? 256 : alpha < 0 ? 0 : alpha);
    return c;
}

static inline void jim_iso_begin(jim_iso *s)
{
    jim_path_begin(&s->path, s->words, s->max);
}

static inline void jim_iso_move(jim_iso *s, jim_iso_pt p)
{
    jim_move(&s->path, p.x, p.y);
}

static inline void jim_iso_line(jim_iso *s, jim_iso_pt p)
{
    jim_line_to(&s->path, p.x, p.y);
}

/* The path so far, stroked with round caps and joins. */
static inline void jim_iso_stroke(jim_iso *s, int width, jim_rgb565 colour, int alpha)
{
    jim_style style = JIM_STYLE(colour);
    style.width = width;
    style.alpha = alpha > 256 ? 256 : alpha;
    style.join = JIM_JOIN_ROUND;
    style.cap = JIM_CAP_ROUND;
    if (style.alpha > 0) {
        jim_stroke(s->c, &s->path, &style);
    }
}

/* The path so far, filled opaque (its edge under an outline drawn after). */
static inline void jim_iso_solid(jim_iso *s, jim_rgb565 tint)
{
    jim_fill_path_solid(s->c, &s->path, tint);
}

/* A face: four screen points, filled opaque. */
static inline void jim_iso_quad(jim_iso *s, jim_iso_pt a, jim_iso_pt b, jim_iso_pt d, jim_iso_pt e, jim_rgb565 tint)
{
    jim_iso_begin(s);
    jim_iso_move(s, a);
    jim_iso_line(s, b);
    jim_iso_line(s, d);
    jim_iso_line(s, e);
    jim_close(&s->path);
    jim_iso_solid(s, tint);
}

/* A box: its top and two front faces filled, then its outline and front edges in one stroke (`width` 0: no lines). */
static inline void jim_iso_draw_box(jim_iso *s, const jim_iso_box *b, jim_rgb565 colour, int glow, int width, int alpha)
{
    const int x1 = b->x + b->lx, y1 = b->y + b->ly, top = b->z + b->h;
    const jim_iso_pt t0 = jim_iso_at(s, b->x, b->y, top), t1 = jim_iso_at(s, x1, b->y, top);
    const jim_iso_pt t2 = jim_iso_at(s, x1, y1, top), t3 = jim_iso_at(s, b->x, y1, top);
    const jim_iso_pt b1 = jim_iso_at(s, x1, b->y, b->z), b2 = jim_iso_at(s, x1, y1, b->z);
    const jim_iso_pt b3 = jim_iso_at(s, b->x, y1, b->z);
    jim_iso_quad(s, t3, t2, b2, b3, jim_iso_tint(colour, JIM_ISO_LEFT(glow)));
    jim_iso_quad(s, t2, t1, b1, b2, jim_iso_tint(colour, JIM_ISO_RIGHT(glow)));
    jim_iso_quad(s, t0, t1, t2, t3, jim_iso_tint(colour, glow));
    if (!width) {
        return;
    }
    jim_iso_begin(s);
    jim_iso_move(s, t0); /* the silhouette */
    jim_iso_line(s, t1);
    jim_iso_line(s, b1);
    jim_iso_line(s, b2);
    jim_iso_line(s, b3);
    jim_iso_line(s, t3);
    jim_close(&s->path);
    jim_iso_move(s, t3); /* the top's front edges and the front corner */
    jim_iso_line(s, t2);
    jim_iso_line(s, t1);
    jim_iso_move(s, t2);
    jim_iso_line(s, b2);
    jim_iso_stroke(s, width, colour, alpha);
}

#endif
