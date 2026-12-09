/*
 * Isolation's checks that run anywhere (ADR 0019): the grants file (privilege.c), the gates' refusals (gates.c) and a
 * module's path checked before it is drawn (jim_path_check). The isolating itself is the unit's: jimos-os-isolatetest.
 */
#include "jim/hal.h"
#include "jim/isolate.h"
#include "jim/os.h"
#include "jim/path.h"
#include "jim/ui.h"

#include "../core/os/src/privilege.h"
#include "support/test.h"

/* Its own minimal HAL (and storage: support/hal_store_none.c), and the host's readability (any memory: nothing is
 * isolated here), so the core's isolate.c and os.c stay out. */
void jim_hal_log(jim_log_level level, const char *module, const char *text)
{
    (void)level, (void)module, (void)text;
}

int jim_isolate_readable(const void *p, uint32_t bytes)
{
    (void)bytes;
    return p != 0;
}

enum {
#define JIM_GATE(name, sig) G_##name,
#define JIM_SUBST(name)
#define JIM_DENY(name)
#include "../core/os/isolated.def"
#undef JIM_GATE
#undef JIM_SUBST
#undef JIM_DENY
    G_COUNT
};

static uint32_t length(const char *s)
{
    uint32_t n = 0;
    while (s[n]) {
        n++;
    }
    return n;
}

static void grants_read_and_written(void)
{
    jim_privilege_reset();
    const char *text = "# a comment\n"
                       "deadbeef org.jimos.chef\n"
                       "  0123ABCD\tcom.example.x # its note\r\n"
                       "123 too.short\n"
                       "deadbeefnot.a.space\n"
                       "cafef00d\n";
    CHECK_EQ_I(jim_privilege_parse(text, length(text)), 2);
    CHECK(jim_os_module_granted("org.jimos.chef", 0xDEADBEEFu));
    CHECK(!jim_os_module_granted("org.jimos.chef", 0xDEADBEEEu)); /* another file of that id */
    CHECK(jim_os_module_granted("com.example.x", 0x0123ABCDu));
    CHECK(!jim_os_module_granted("too.short", 0x123u));
    CHECK(!jim_os_module_granted(0, 0));

    CHECK_EQ_I(jim_os_module_grant("org.jimos.halo", 0x00000001u), 0);
    CHECK(jim_os_module_granted("org.jimos.halo", 1u));
    CHECK_EQ_I(jim_os_module_grant("org.jimos.chef", 0x11111111u), 0); /* a new file: the grant moves to it */
    CHECK(!jim_os_module_granted("org.jimos.chef", 0xDEADBEEFu));
    CHECK(jim_os_module_granted("org.jimos.chef", 0x11111111u));
    CHECK_EQ_I(jim_os_module_grant("", 1u), -1);
    CHECK_EQ_I(jim_os_module_revoke("com.example.x"), 0);
    CHECK(!jim_os_module_granted("com.example.x", 0x0123ABCDu));
    CHECK_EQ_I(jim_os_module_revoke("com.example.x"), -1);

    static char out[1024];
    const uint32_t n = jim_privilege_text(out, sizeof out);
    CHECK(n > 0 && out[0] == '#');
    jim_privilege_reset();
    CHECK(!jim_os_module_granted("org.jimos.halo", 1u));
    CHECK_EQ_I(jim_privilege_parse(out, n), 2); /* the file it writes reads back the same */
    CHECK(jim_os_module_granted("org.jimos.halo", 1u));
    CHECK(jim_os_module_granted("org.jimos.chef", 0x11111111u));

    jim_privilege_reset();
    for (uint32_t i = 0; i < JIM_PRIVILEGE_MAX + 2u; i++) { /* more than it keeps: refused, never past the table */
        char id[16] = "m.";
        id[2] = (char)('a' + i % 26u);
        id[3] = (char)('a' + i / 26u);
        id[4] = 0;
        (void)jim_os_module_grant(id, i);
    }
    CHECK(jim_os_module_granted("m.aa", 0));
    CHECK(jim_os_module_granted("m.lc", 63u));   /* the 64th, kept */
    CHECK(!jim_os_module_granted("m.mc", 64u));  /* the 65th: refused */
    jim_privilege_reset();
}

static void gates_refuse(void)
{
    static char unended[300];
    for (uint32_t i = 0; i < sizeof unended; i++) {
        unended[i] = 'x';
    }
    jim_canvas *canvas = (jim_canvas *)(uintptr_t)0x1000; /* never drawn on: each call below is refused first */
    uintptr_t a[10] = { 0 };
    uintptr_t r = 0;
    CHECK_EQ_I(jim_isolate_gate_call(G_COUNT, a, &r), -1); /* no such gate */
    a[0] = (uintptr_t)canvas;
    jim_isolate_gate_canvas(0);
    CHECK_EQ_I(jim_isolate_gate_call(G_jim_fill, a, &r), -1); /* no drawing call under way */
    jim_isolate_gate_canvas(canvas);
    a[0] = (uintptr_t)canvas + 4u;
    CHECK_EQ_I(jim_isolate_gate_call(G_jim_fill, a, &r), -1); /* not the canvas it was handed */
    a[0] = (uintptr_t)canvas;
    a[4] = (uintptr_t)unended;
    CHECK_EQ_I(jim_isolate_gate_call(G_jim_text, a, &r), -1); /* a string with no end within 256 */

    static int16_t words[16];
    static jim_path p;
    jim_path_begin(&p, words, 16);
    jim_move(&p, 0, 0);
    jim_line_to(&p, 100, 100);
    words[0] = 2; /* a line with no pen down */
    static const jim_style style = JIM_STYLE(0xFFFF);
    a[1] = (uintptr_t)&p;
    a[2] = (uintptr_t)&style;
    CHECK_EQ_I(jim_isolate_gate_call(G_jim_stroke, a, &r), -1);
    a[1] = 0;
    CHECK_EQ_I(jim_isolate_gate_call(G_jim_stroke, a, &r), -1); /* no path */
    jim_isolate_gate_canvas(0);

    /* A gate with no canvas, made: the strings are copies */
    jim_ui_set_recording(1);
    jim_ui_begin();
    a[0] = (uintptr_t)"gated";
    a[1] = (uintptr_t)"it";
    a[2] = 1;
    CHECK_EQ_I(jim_isolate_gate_call(G_jim_ui_note, a, &r), 0);
    const jim_ui_item *item = jim_ui_find("gated");
    CHECK(item && item->value[0] == 'i' && item->value[1] == 't' && item->x == 1);
    a[1] = 0; /* null: an empty text */
    CHECK_EQ_I(jim_isolate_gate_call(G_jim_ui_note, a, &r), 0);
}

static void paths_checked(void)
{
    static int16_t words[64];
    static jim_path p;
    jim_path_begin(&p, words, 64);
    jim_move(&p, 10, 20);
    jim_line_to(&p, 300, -40);
    jim_curve_to(&p, 1, 2, 3, 4, 5, 600);
    jim_close(&p);
    jim_line_to(&p, 7, 7); /* after a close: a move first, then the line */
    const jim_path built = p;
    CHECK(jim_path_check(&p));
    for (int i = 0; i < 4; i++) {
        CHECK_EQ_I(p.box[i], built.box[i]);
    }
    CHECK_EQ_I(p.x, built.x);
    CHECK_EQ_I(p.y, built.y);
    CHECK_EQ_I(p.open, built.open);

    jim_path q = built;
    q.used = built.used - 1; /* a line cut short */
    CHECK(!jim_path_check(&q) && q.bad);
    q = built;
    q.used = q.max + 1;
    CHECK(!jim_path_check(&q));
    q = built;
    words[0] = 9; /* no such op */
    CHECK(!jim_path_check(&q));
    words[0] = 1;
    q = built;
    const int16_t x = words[1];
    words[1] = 32000; /* too far out to draw (1024 px, in 1/16 px) */
    CHECK(!jim_path_check(&q));
    words[1] = x;
    q = built;
    q.words = 0;
    CHECK(!jim_path_check(&q));
    q = built;
    q.used = 0;
    CHECK(jim_path_check(&q)); /* empty: nothing to draw, nothing wrong */
}

int main(void)
{
    RUN(grants_read_and_written);
    RUN(gates_refuse);
    RUN(paths_checked);
    return test_summary();
}
