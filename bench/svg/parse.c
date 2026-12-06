/*
 * A tiny SVG subset parser into an svgp_scene (a prototype for docs/plans/svg.md, E158; option A, and the build-time
 * converter's front end for option B).
 *
 * The subset is what the survey found the stock screens use (tools/research/firmware/svg_features.py): svg (width,
 * height, viewBox: a scale and an offset), g (id, display, inherited paint), path (M L H V C S Q T Z, absolute and
 * relative, implicit repeats), line, polyline, polygon, circle, ellipse, rect; fill, stroke, stroke-width,
 * stroke-linecap, stroke-linejoin, display, opacity. Skipped: defs, clipPath, use, text and anything unknown (their
 * subtree). Refused: entities (no expansion, ever), CDATA, arcs, transforms other than none.
 *
 * Robustness: every read is checked against the length, every write against the scene's arrays, nesting is bounded,
 * numbers are bounded (|v| < 2048 px), and an error stops the parse with the scene holding what came before. Nothing
 * recurses on the input.
 */
#include "svgp.h"

#define DEPTH 16

typedef struct style {
    jim_rgb565 fill, stroke;
    uint8_t has_fill, has_stroke, cap, join, hidden, alpha;
    uint16_t width, group;
} style;

typedef struct parser {
    const char *p, *end;
    svgp_scene *s;
    int32_t scale;  /* Q16: user units to pixels */
    int32_t ox, oy; /* the viewBox's origin, JIM_SUB units */
    int error;
} parser;

static int space(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

static int letter(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == ':' || c == '-' ||
           (c >= '0' && c <= '9') || c == '.';
}

static int starts(const parser *q, const char *at, const char *word)
{
    for (; *word; word++, at++) {
        if (at >= q->end || *at != *word) {
            return 0;
        }
    }
    return 1;
}

/* Find `word` from q->p; leave q->p after it. 0: not found (q->p at the end). */
static int skip_past(parser *q, const char *word)
{
    for (; q->p < q->end; q->p++) {
        if (starts(q, q->p, word)) {
            while (*word++) {
                q->p++;
            }
            return 1;
        }
    }
    return 0;
}

/* ---------------------------------------------------------------- numbers */

/* A number at *at (bounded by end) into JIM_SUB units, unscaled. 0: none there. */
static int number(const char **at, const char *end, int32_t *out)
{
    const char *p = *at;
    while (p < end && (space(*p) || *p == ',')) {
        p++;
    }
    int neg = 0;
    if (p < end && (*p == '-' || *p == '+')) {
        neg = *p == '-';
        p++;
    }
    uint32_t m = 0;
    int e10 = 0, digits = 0, seen = 0;
    while (p < end && *p >= '0' && *p <= '9') {
        if (m < 10000000u) {
            m = m * 10u + (uint32_t)(*p - '0');
        } else {
            e10++;
        }
        p++;
        seen = 1;
    }
    if (p < end && *p == '.') {
        p++;
        while (p < end && *p >= '0' && *p <= '9') {
            if (m < 10000000u && digits < 6) {
                m = m * 10u + (uint32_t)(*p - '0');
                e10--;
                digits++;
            }
            p++;
            seen = 1;
        }
    }
    if (!seen) {
        return 0;
    }
    if (p < end && (*p == 'e' || *p == 'E') && p + 1 < end &&
        ((p[1] >= '0' && p[1] <= '9') || ((p[1] == '-' || p[1] == '+') && p + 2 < end && p[2] >= '0' && p[2] <= '9'))) {
        p++;
        int eneg = 0, ex = 0;
        if (*p == '-' || *p == '+') {
            eneg = *p == '-';
            p++;
        }
        while (p < end && *p >= '0' && *p <= '9') {
            ex = ex < 100 ? ex * 10 + (*p - '0') : ex;
            p++;
        }
        e10 += eneg ? -ex : ex;
    }
    /* m x 10^e10 x 16, rounded; |v| < 2048 px. */
    uint32_t v = m * 16u; /* m < 10^8: under 2^31 */
    if (e10 > 0) {
        for (; e10 > 0; e10--) {
            if (v > 32767u * 16u) {
                return -1;
            }
            v *= 10u;
        }
    } else if (e10 < 0) {
        uint32_t d = 1;
        for (; e10 < 0 && d < 100000000u; e10++) {
            d *= 10u;
        }
        v = e10 < 0 ? 0 : (v + d / 2u) / d;
    }
    if (v >= 2048u * 16u) {
        return -1;
    }
    *out = neg ? -(int32_t)v : (int32_t)v;
    *at = p;
    return 1;
}

static int32_t scaled(const parser *q, int32_t v)
{
    return (v * (q->scale >> 4)) >> 12; /* |v| < 2^15, scale >> 4 < 2^14 (a scale under 4) */
}

/* ---------------------------------------------------------------- the scene's writer */

static int put(parser *q, int16_t w)
{
    if (q->s->used >= q->s->max_words) {
        q->error = SVGP_E_FULL;
        return 0;
    }
    q->s->words[q->s->used++] = w;
    return 1;
}

static int put_point(parser *q, int32_t x, int32_t y)
{
    const int32_t px = scaled(q, x) - q->ox, py = scaled(q, y) - q->oy;
    if (px < -32000 || px > 32000 || py < -32000 || py > 32000) {
        q->error = SVGP_E_SYNTAX;
        return 0;
    }
    return put(q, (int16_t)px) && put(q, (int16_t)py);
}

static uint16_t add_name(parser *q, const char *v, const char *e)
{
    svgp_scene *s = q->s;
    if (s->names_used + (uint32_t)(e - v) + 1u > s->names_max) {
        q->error = SVGP_E_FULL;
        return 0;
    }
    uint16_t index = 0;
    for (uint32_t i = 0; i < s->names_used; i++) {
        index += s->names[i] == 0;
    }
    for (; v < e; v++) {
        s->names[s->names_used++] = *v;
    }
    s->names[s->names_used++] = 0;
    return (uint16_t)(index + 1u);
}

/* ---------------------------------------------------------------- attributes */

typedef struct attr {
    const char *name, *name_end, *value, *value_end;
} attr;

static int is(const attr *a, const char *name)
{
    const char *p = a->name;
    for (; *name; name++, p++) {
        if (p >= a->name_end || *p != *name) {
            return 0;
        }
    }
    return p == a->name_end;
}

static int value_is(const attr *a, const char *word)
{
    const char *p = a->value;
    for (; *word; word++, p++) {
        if (p >= a->value_end || *p != *word) {
            return 0;
        }
    }
    return p == a->value_end;
}

static int hex(char c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

/* A paint: 1 a colour, 0 none, -1 not understood. */
static int paint(const attr *a, jim_rgb565 *out)
{
    if (value_is(a, "none")) {
        return 0;
    }
    const char *v = a->value;
    const long n = a->value_end - v;
    if (n == 7 && v[0] == '#') {
        int c[6];
        for (int i = 0; i < 6; i++) {
            if ((c[i] = hex(v[i + 1])) < 0) {
                return -1;
            }
        }
        *out = JIM_RGB(c[0] * 16 + c[1], c[2] * 16 + c[3], c[4] * 16 + c[5]);
        return 1;
    }
    if (n == 4 && v[0] == '#') {
        int c[3];
        for (int i = 0; i < 3; i++) {
            if ((c[i] = hex(v[i + 1])) < 0) {
                return -1;
            }
        }
        *out = JIM_RGB(c[0] * 17, c[1] * 17, c[2] * 17);
        return 1;
    }
    if (value_is(a, "black")) {
        *out = JIM_BLACK;
        return 1;
    }
    if (value_is(a, "white")) {
        *out = JIM_WHITE;
        return 1;
    }
    return -1;
}

/* Paint and stroke attributes shared by g and shapes. */
static void style_attr(parser *q, style *st, const attr *a)
{
    jim_rgb565 c;
    int k;
    if (is(a, "fill")) {
        if ((k = paint(a, &c)) >= 0) {
            st->has_fill = (uint8_t)k;
            st->fill = k ? c : st->fill;
        }
    } else if (is(a, "stroke")) {
        if ((k = paint(a, &c)) >= 0) {
            st->has_stroke = (uint8_t)k;
            st->stroke = k ? c : st->stroke;
        }
    } else if (is(a, "stroke-width")) {
        const char *p = a->value;
        int32_t v;
        if (number(&p, a->value_end, &v) == 1 && v >= 0) {
            v = scaled(q, v);
            st->width = (uint16_t)(v > 255 ? 255 : v);
        }
    } else if (is(a, "stroke-linecap")) {
        st->cap = value_is(a, "round") ? SVGP_ROUND : value_is(a, "square") ? SVGP_SQUARE : SVGP_BUTT;
    } else if (is(a, "stroke-linejoin")) {
        st->join = value_is(a, "round") ? SVGP_ROUND_JOIN : value_is(a, "bevel") ? SVGP_BEVEL : SVGP_MITER;
    } else if (is(a, "display")) {
        st->hidden = value_is(a, "none");
    } else if (is(a, "opacity")) {
        const char *p = a->value;
        int32_t v;
        if (number(&p, a->value_end, &v) == 1) {
            v = v < 0 ? 0 : v > 16 ? 16 : v;
            st->alpha = (uint8_t)((st->alpha * v) >> 4);
        }
    }
}

/* ---------------------------------------------------------------- path data */

static int path_data(parser *q, const char *p, const char *end)
{
    int32_t x = 0, y = 0, sx = 0, sy = 0, cx = 0, cy = 0; /* pen, subpath start, last control (unscaled) */
    char cmd = 0, last = 0;
    int moved = 0;
    for (;;) {
        while (p < end && (space(*p) || *p == ',')) {
            p++;
        }
        if (p >= end) {
            break;
        }
        const char ch = *p;
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z')) {
            cmd = ch;
            p++;
        } else if (!cmd) {
            return SVGP_E_SYNTAX;
        } else if (cmd == 'M') {
            cmd = 'L'; /* numbers after a move: lines */
        } else if (cmd == 'm') {
            cmd = 'l';
        }
        const int rel = cmd >= 'a';
        const int32_t bx = rel ? x : 0, by = rel ? y : 0;
        int32_t v[6];
        int n = 0;
        switch (cmd | 0x20) {
        case 'z':
            if (!moved || !put(q, SVGP_CLOSE)) {
                return q->error ? q->error : SVGP_E_SYNTAX;
            }
            x = cx = sx;
            y = cy = sy;
            last = 'z';
            cmd = 0; /* numbers after a close are an error */
            continue;
        case 'm': case 'l': case 't': n = 2; break;
        case 'h': case 'v': n = 1; break;
        case 'c': n = 6; break;
        case 's': case 'q': n = 4; break;
        default: return SVGP_E_UNSUPPORTED; /* arcs, and anything else */
        }
        for (int i = 0; i < n; i++) {
            if (number(&p, end, &v[i]) != 1) {
                return SVGP_E_SYNTAX;
            }
        }
        const char c = (char)(cmd | 0x20);
        if (c != 'm' && !moved) {
            return SVGP_E_SYNTAX;
        }
        if (c == 'm') {
            x = sx = cx = bx + v[0];
            y = sy = cy = by + v[1];
            if (!put(q, SVGP_MOVE) || !put_point(q, x, y)) {
                return q->error;
            }
            moved = 1;
        } else if (c == 'l' || c == 'h' || c == 'v') {
            x = c == 'v' ? x : (c == 'h' ? bx + v[0] : bx + v[0]);
            y = c == 'h' ? y : (c == 'v' ? by + v[0] : by + v[1]);
            cx = x;
            cy = y;
            if (!put(q, SVGP_LINE) || !put_point(q, x, y)) {
                return q->error;
            }
        } else {
            int32_t x1, y1, x2, y2, ex, ey;
            const int smooth = c == 's' || c == 't';
            const int cubic_prev = last == 'c' || last == 's', quad_prev = last == 'q' || last == 't';
            int32_t qx, qy; /* a quadratic's control */
            if (c == 'c') {
                x1 = bx + v[0]; y1 = by + v[1]; x2 = bx + v[2]; y2 = by + v[3]; ex = bx + v[4]; ey = by + v[5];
            } else if (c == 's') {
                x1 = cubic_prev ? 2 * x - cx : x;
                y1 = cubic_prev ? 2 * y - cy : y;
                x2 = bx + v[0]; y2 = by + v[1]; ex = bx + v[2]; ey = by + v[3];
            } else {
                if (c == 'q') {
                    qx = bx + v[0]; qy = by + v[1]; ex = bx + v[2]; ey = by + v[3];
                } else {
                    qx = quad_prev ? 2 * x - cx : x;
                    qy = quad_prev ? 2 * y - cy : y;
                    ex = bx + v[0]; ey = by + v[1];
                }
                /* the quadratic as a cubic: controls 2/3 of the way to its control */
                x1 = x + (2 * (qx - x)) / 3; y1 = y + (2 * (qy - y)) / 3;
                x2 = ex + (2 * (qx - ex)) / 3; y2 = ey + (2 * (qy - ey)) / 3;
            }
            (void)smooth;
            if (!put(q, SVGP_CUBIC) || !put_point(q, x1, y1) || !put_point(q, x2, y2) || !put_point(q, ex, ey)) {
                return q->error;
            }
            cx = (c == 'q' || c == 't') ? qx : x2;
            cy = (c == 'q' || c == 't') ? qy : y2;
            x = ex;
            y = ey;
        }
        if (x < -32767 || x > 32767 || y < -32767 || y > 32767) {
            return SVGP_E_SYNTAX;
        }
        last = c;
    }
    return SVGP_OK;
}

/* ---------------------------------------------------------------- elements */

static int shape_begin(parser *q, const style *st, uint16_t id, uint32_t *first)
{
    svgp_scene *s = q->s;
    if (s->count >= s->max_shapes) {
        q->error = SVGP_E_FULL;
        return 0;
    }
    *first = s->used;
    (void)st;
    (void)id;
    return 1;
}

static void shape_end(parser *q, const style *st, uint16_t id, uint32_t first)
{
    svgp_scene *s = q->s;
    if (!put(q, SVGP_END)) {
        return;
    }
    if (s->used - first <= 1u || (!st->has_fill && !st->has_stroke)) {
        s->used = first; /* nothing to draw */
        return;
    }
    svgp_shape *sh = &s->shapes[s->count++];
    *sh = (svgp_shape){ .path = first, .id = id, .group = st->group, .fill = st->fill, .stroke = st->stroke,
                        .width = st->width, .has_fill = st->has_fill, .has_stroke = st->has_stroke && st->width,
                        .cap = st->cap, .join = st->join, .hidden = st->hidden, .alpha = st->alpha };
    svgp_update_box(s, sh);
}

/* A shape element's geometry from its attributes. */
static int geometry(parser *q, const char *tag, const char *tag_end, const attr *as, int n, style *st, uint16_t id)
{
    int32_t v[6] = { 0 }; /* x1 y1 x2 y2 / cx cy r . rx ry / x y w h (a rect's rx: its corners, not drawn) */
    const char *d = 0, *d_end = 0;
    const long len = tag_end - tag;
#define TAG(w) (len == (long)sizeof(w) - 1 && starts(q, tag, w))
    for (int i = 0; i < n; i++) {
        const attr *a = &as[i];
        static const char *const names[] = { "x1", "y1", "x2", "y2", "cx", "cy", "r", "rx", "ry", "x", "y", "width", "height" };
        static const int8_t slot[] = { 0, 1, 2, 3, 0, 1, 2, 4, 5, 0, 1, 2, 3 };
        if (is(a, "d") || is(a, "points")) {
            d = a->value;
            d_end = a->value_end;
            continue;
        }
        for (unsigned k = 0; k < sizeof names / sizeof names[0]; k++) {
            if (is(a, names[k])) {
                const char *p = a->value;
                if (number(&p, a->value_end, &v[slot[k]]) != 1) {
                    return SVGP_E_SYNTAX;
                }
            }
        }
    }
    uint32_t first;
    if (!shape_begin(q, st, id, &first)) {
        return q->error;
    }
    if (TAG("path")) {
        if (!d) {
            return SVGP_OK;
        }
        const int e = path_data(q, d, d_end);
        if (e) {
            q->s->used = first;
            return e;
        }
    } else if (TAG("line")) {
        if (!put(q, SVGP_MOVE) || !put_point(q, v[0], v[1]) || !put(q, SVGP_LINE) || !put_point(q, v[2], v[3])) {
            return q->error;
        }
        st->has_fill = 0; /* a line has no inside */
    } else if (TAG("polyline") || TAG("polygon")) {
        const char *p = d;
        int32_t x, y;
        int k = 0;
        while (p && number(&p, d_end, &x) == 1) {
            if (number(&p, d_end, &y) != 1) {
                return SVGP_E_SYNTAX;
            }
            if (!put(q, k++ ? SVGP_LINE : SVGP_MOVE) || !put_point(q, x, y)) {
                return q->error;
            }
        }
        if (TAG("polygon") && k && !put(q, SVGP_CLOSE)) {
            return q->error;
        }
    } else if (TAG("circle") || TAG("ellipse")) {
        const int32_t cx = v[0], cy = v[1];
        const int32_t rx = TAG("circle") ? v[2] : v[4], ry = TAG("circle") ? v[2] : v[5];
        if (rx <= 0 || ry <= 0) {
            q->s->used = first;
            return SVGP_OK;
        }
        const int32_t kx = (rx * 18096) >> 15, ky = (ry * 18096) >> 15; /* 0.5523: four cubics */
        const int32_t pts[] = { cx + rx, cy,      cx + rx, cy + ky, cx + kx, cy + ry, cx,      cy + ry,
                                cx - kx, cy + ry, cx - rx, cy + ky, cx - rx, cy,      cx - rx, cy - ky,
                                cx - kx, cy - ry, cx,      cy - ry, cx + kx, cy - ry, cx + rx, cy - ky, cx + rx, cy };
        if (!put(q, SVGP_MOVE) || !put_point(q, pts[0], pts[1])) {
            return q->error;
        }
        for (int i = 2; i < 26; i += 6) {
            if (!put(q, SVGP_CUBIC) || !put_point(q, pts[i], pts[i + 1]) || !put_point(q, pts[i + 2], pts[i + 3]) ||
                !put_point(q, pts[i + 4], pts[i + 5])) {
                return q->error;
            }
        }
        if (!put(q, SVGP_CLOSE)) {
            return q->error;
        }
    } else if (TAG("rect")) {
        const int32_t x = v[0], y = v[1], w = v[2], h = v[3];
        if (w <= 0 || h <= 0) {
            q->s->used = first;
            return SVGP_OK;
        }
        if (!put(q, SVGP_MOVE) || !put_point(q, x, y) || !put(q, SVGP_LINE) || !put_point(q, x + w, y) ||
            !put(q, SVGP_LINE) || !put_point(q, x + w, y + h) || !put(q, SVGP_LINE) || !put_point(q, x, y + h) ||
            !put(q, SVGP_CLOSE)) {
            return q->error;
        }
    }
#undef TAG
    shape_end(q, st, id, first);
    return q->error;
}

#define MAX_ATTRS 24

/* The root's size: viewBox to the canvas (a scale, an offset). */
static void root(parser *q, const attr *as, int n)
{
    int32_t vb[4] = { 0, 0, 0, 0 }, w = 0;
    int have = 0;
    for (int i = 0; i < n; i++) {
        const char *p = as[i].value;
        if (is(&as[i], "viewBox")) {
            have = 1;
            for (int k = 0; k < 4; k++) {
                if (number(&p, as[i].value_end, &vb[k]) != 1) {
                    have = 0;
                }
            }
        } else if (is(&as[i], "width")) {
            number(&p, as[i].value_end, &w);
        }
    }
    if (have && vb[2] > 0) {
        /* the art fills the screen's width (320 px): scale = 320 / viewBox width, Q16 */
        q->scale = (int32_t)(((uint32_t)320u * 16u << 15) / (uint32_t)vb[2]) << 1;
        q->ox = scaled(q, vb[0]);
        q->oy = scaled(q, vb[1]);
    }
    (void)w;
}

int svgp_parse(svgp_scene *s, const char *text, size_t length)
{
    parser q = { text, text + length, s, 1 << 16, 0, 0, 0 };
    style stack[DEPTH];
    stack[0] = (style){ .fill = JIM_BLACK, .has_fill = 1, .width = 16, .alpha = 255 };
    int depth = 0, skip = 0; /* skip: inside an element whose subtree we ignore, how deep */
    int seen_root = 0;
    while (q.p < q.end) {
        if (*q.p != '<') {
            q.p++;
            continue;
        }
        if (starts(&q, q.p, "<!--")) {
            if (!skip_past(&q, "-->")) {
                return SVGP_E_SYNTAX;
            }
            continue;
        }
        if (starts(&q, q.p, "<?")) {
            if (!skip_past(&q, "?>")) {
                return SVGP_E_SYNTAX;
            }
            continue;
        }
        if (starts(&q, q.p, "<![CDATA[")) {
            return SVGP_E_UNSUPPORTED;
        }
        if (starts(&q, q.p, "<!")) { /* DOCTYPE: never with an internal subset (entities) */
            const char *p = q.p;
            for (; p < q.end && *p != '>'; p++) {
                if (*p == '[') {
                    return SVGP_E_UNSUPPORTED;
                }
            }
            if (p >= q.end) {
                return SVGP_E_SYNTAX;
            }
            q.p = p + 1;
            continue;
        }
        if (starts(&q, q.p, "</")) {
            if (!skip_past(&q, ">")) {
                return SVGP_E_SYNTAX;
            }
            if (skip) {
                skip--;
            } else if (depth > 0) {
                depth--;
            }
            continue;
        }
        /* A start tag: its name, its attributes, then > or />. */
        q.p++;
        const char *tag = q.p;
        while (q.p < q.end && letter(*q.p)) {
            q.p++;
        }
        const char *tag_end = q.p;
        if (tag == tag_end) {
            return SVGP_E_SYNTAX;
        }
        attr as[MAX_ATTRS];
        int n = 0, empty = 0;
        for (;;) {
            while (q.p < q.end && space(*q.p)) {
                q.p++;
            }
            if (q.p >= q.end) {
                return SVGP_E_SYNTAX;
            }
            if (*q.p == '>') {
                q.p++;
                break;
            }
            if (*q.p == '/' && q.p + 1 < q.end && q.p[1] == '>') {
                q.p += 2;
                empty = 1;
                break;
            }
            attr a;
            a.name = q.p;
            while (q.p < q.end && letter(*q.p)) {
                q.p++;
            }
            a.name_end = q.p;
            while (q.p < q.end && space(*q.p)) {
                q.p++;
            }
            if (a.name == a.name_end || q.p >= q.end || *q.p != '=') {
                return SVGP_E_SYNTAX;
            }
            q.p++;
            while (q.p < q.end && space(*q.p)) {
                q.p++;
            }
            if (q.p >= q.end || (*q.p != '"' && *q.p != '\'')) {
                return SVGP_E_SYNTAX;
            }
            const char quote = *q.p++;
            a.value = q.p;
            while (q.p < q.end && *q.p != quote) {
                if (*q.p == '<') {
                    return SVGP_E_SYNTAX;
                }
                q.p++;
            }
            if (q.p >= q.end) {
                return SVGP_E_SYNTAX;
            }
            a.value_end = q.p++;
            if (n < MAX_ATTRS) {
                as[n++] = a;
            }
        }
        if (skip) {
            skip += !empty;
            continue;
        }
        const long len = tag_end - tag;
#define TAG(w) (len == (long)sizeof(w) - 1 && starts(&q, tag, w))
        if (TAG("svg")) {
            if (seen_root) {
                return SVGP_E_UNSUPPORTED; /* nested svg */
            }
            seen_root = 1;
            root(&q, as, n);
            continue; /* the root's paint: not taken */
        }
        if (!seen_root) {
            return SVGP_E_SYNTAX;
        }
        const int container = TAG("g");
        const int drawn = TAG("path") || TAG("line") || TAG("polyline") || TAG("polygon") || TAG("circle") ||
                          TAG("ellipse") || TAG("rect");
        if (!container && !drawn) {
            skip = !empty; /* defs, clipPath, text, use...: the subtree ignored */
            continue;
        }
        style st = stack[depth];
        uint16_t id = 0;
        for (int i = 0; i < n; i++) {
            if (is(&as[i], "transform") || is(&as[i], "clip-path")) {
                if (!value_is(&as[i], "")) {
                    st.hidden = st.hidden; /* a prototype: noted, not applied */
                }
            } else if (is(&as[i], "id")) {
                id = add_name(&q, as[i].value, as[i].value_end);
                if (q.error) {
                    return q.error;
                }
            } else {
                style_attr(&q, &st, &as[i]);
            }
        }
        if (container) {
            if (id) {
                st.group = id;
            }
            if (!empty) {
                if (depth + 1 >= DEPTH) {
                    return SVGP_E_DEPTH;
                }
                stack[++depth] = st;
            }
            continue;
        }
        const int e = geometry(&q, tag, tag_end, as, n, &st, id);
        if (e) {
            return e;
        }
        if (!empty) {
            skip = 1; /* a shape's children (title, desc): ignored */
        }
#undef TAG
    }
    return seen_root ? SVGP_OK : SVGP_E_SYNTAX;
}
