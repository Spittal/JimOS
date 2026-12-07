/*
 * The start screen (splash.h). The logo's pieces (jim_ui_logo_pieces: the face, then J, i, m, O, S) arrive one by one:
 *
 *      0- 450 ms  the face opens from its middle row out
 *    250-1140 ms  each letter drops from above, 110 ms after the one before, and bounces twice as it lands; in the
 *                 encoders' colours, blue, green, white, orange, blue
 *   1250-1650 ms  a sweep from left to right turns the letters white
 *   from 1800 ms  if the setup isn't back yet: four dots under the logo light in turn, one every 150 ms
 *
 * Integer arithmetic only, all of it a function of the time, so a frame is the same whenever it is drawn (the
 * simulator's goldens). Main loop only: JIM_COLD.
 */
#include "splash.h"

#include "jim/module.h"
#include "jim/ui.h"

#define FACE_MS 450
#define DROP_FIRST_MS 250
#define DROP_EVERY_MS 110
#define DROP_MS 450
#define DROP_PX 48
#define SWEEP_FROM_MS 1250
#define SWEEP_MS 400
#define DOT_MS 150
#define DOTS_GAP 10 /* rows between the logo and the dots */

/* 0..1024 of the way through [from, from + span) at `ms`, held at the ends. */
JIM_COLD static int progress(uint32_t ms, int from, int span)
{
    const int t = (int)ms - from;
    return t <= 0 ? 0 : t >= span ? 1024 : t * 1024 / span;
}

/* How far above its place a letter is, `p` (0..1024) through its drop: a fall that speeds up (60%), then a bounce of
 * 8 rows (25%), then one of 2 (the rest). */
JIM_COLD static int drop_offset(int p)
{
    if (p < 614) {
        const int u = 614 - p; /* 0..614: the way still to fall */
        return DROP_PX * u / 614 * u / 614;
    }
    if (p < 870) {
        const int u = (p - 614) * 1024 / 256; /* 0..1024 */
        return 8 * 4 * u / 1024 * (1024 - u) / 1024;
    }
    const int u = (p - 870) * 1024 / 154;
    return 2 * 4 * u / 1024 * (1024 - u) / 1024;
}

JIM_COLD void jim_splash_draw(const jim_canvas *c, uint32_t ms, int waiting)
{
    jim_fill(c, c->x0, c->y0, c->x0 + c->width, c->y0 + c->height, JIM_BLACK);
    const jim_rect a = jim_ui_safe();
    const int x = a.x0 + (a.x1 - a.x0 - JIM_UI_LOGO_W) / 2;
    const int y = a.y0 + (a.y1 - a.y0 - JIM_UI_LOGO_H - DOTS_GAP) / 2;

    /* the face, opening from its middle row */
    const jim_rect face = jim_ui_logo_pieces[0];
    const int mid = (face.y0 + face.y1) / 2, half = (face.y1 - face.y0 + 1) / 2;
    const int p = progress(ms, 0, FACE_MS);
    const int open = half * (2048 - (1024 - p) * (1024 - p) / 512) / 2048; /* eased out: quick, then settling */
    if (open > 0) {
        jim_ui_logo_part(c, x, y, (jim_rect){ face.x0, mid - open, face.x1, mid + open }, JIM_UI_TEXT);
    }

    /* the letters, dropping in, then swept white from the left */
    const int sweep = face.x0 + (JIM_UI_LOGO_W + 8) * progress(ms, SWEEP_FROM_MS, SWEEP_MS) / 1024;
    for (int i = 1; i < JIM_UI_LOGO_PIECES; i++) {
        const int start = DROP_FIRST_MS + (i - 1) * DROP_EVERY_MS;
        if ((int)ms < start) {
            continue;
        }
        const jim_rect box = jim_ui_logo_pieces[i];
        const int ly = y - drop_offset(progress(ms, start, DROP_MS));
        const jim_rgb565 colour = jim_ui_encoder_colour((jim_encoder)((i - 1) % JIM_ENCODER_COUNT));
        const int cut = sweep < box.x0 ? box.x0 : sweep > box.x1 ? box.x1 : sweep;
        if (cut > box.x0) {
            jim_ui_logo_part(c, x, ly, (jim_rect){ box.x0, box.y0, cut, box.y1 }, JIM_UI_TEXT);
        }
        if (cut < box.x1) {
            jim_ui_logo_part(c, x, ly, (jim_rect){ cut, box.y0, box.x1, box.y1 }, colour);
        }
    }
    jim_ui_note("start", "JimOS", x, y, JIM_UI_LOGO_W, JIM_UI_LOGO_H);

    /* still waiting for the setup: four dots, lit in turn */
    if (waiting) {
        const int size = 4, gap = 6, w = 4 * size + 3 * gap;
        const int dx = a.x0 + (a.x1 - a.x0 - w) / 2, dy = y + JIM_UI_LOGO_H + DOTS_GAP;
        const int lit = (int)((ms / DOT_MS) % 4u);
        for (int d = 0; d < 4; d++) {
            const int x0 = dx + d * (size + gap);
            jim_fill(c, x0, dy, x0 + size, dy + size, d == lit ? jim_ui_encoder_colour((jim_encoder)d) : JIM_UI_LINE);
        }
    }
    jim_ui_note("start.waiting", waiting ? "yes" : "no", a.x0, a.y0, 1, 1);
}
