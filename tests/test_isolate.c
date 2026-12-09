/*
 * Isolation's checks that run anywhere (ADR 0019): the grants file (privilege.c), an isolated module's list checked
 * before it joins the frame (jim_list_check, E234), the drawing library's working state moved (jim/gfx_work.h,
 * jim/ui_work.h) and a module's path checked before it is drawn (jim_path_check). The isolating itself is the unit's: jimos-os-isolatetest.
 */
#include "jim/gfx_work.h"
#include "jim/hal.h"
#include "jim/isolate.h"
#include "jim/os.h"
#include "jim/path.h"
#include "jim/ui.h"
#include "jim/ui_work.h"

#include "../core/os/src/privilege.h"
#include "jim/modfile.h"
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

/* E273 (ADR 0020, section 1): each Asked capability granted by itself, to a file (its id and CRC). */
static void capabilities_granted(void)
{
    const uint32_t storage = JIM_MODFILE_CAP_STORAGE, screen_set = JIM_MODFILE_CAP_SCREEN_SET;
    jim_privilege_reset();
    const char *text = "deadbeef org.jimos.chef\n"                    /* the format before E273: privileged */
                       "11111111 org.jimos.halo privileged\n"
                       "grant 0123abcd com.example.notes storage screen-set # both\n"
                       "grant 22222222 com.example.one storage\n"
                       "grant 33333333 com.example.odd storage transport flying\n" /* an Open one, an unknown: left out */
                       "44444444 com.example.none nothing\n"
                       /* a capability on a line that starts with a CRC: a JimOS before E273 would read that line
                        * as privileges, so it grants nothing here either; nor privileges on a "grant" line */
                       "66666666 com.example.bare storage\n"
                       "grant 77777777 com.example.up privileged\n"
                       "grant 88888888 com.example.wordless\n";
    CHECK_EQ_I(jim_privilege_parse(text, length(text)), 5);
    CHECK_EQ_I(jim_os_module_granted_caps("com.example.bare", 0x66666666u), 0);
    CHECK(!jim_os_module_granted("com.example.bare", 0x66666666u));
    CHECK(!jim_os_module_granted("com.example.up", 0x77777777u));
    CHECK_EQ_I(jim_os_module_granted_caps("com.example.up", 0x77777777u), 0);
    CHECK(!jim_os_module_granted("com.example.wordless", 0x88888888u));
    CHECK_EQ_I(jim_os_module_granted_caps("com.example.wordless", 0x88888888u), 0);
    CHECK(jim_os_module_granted("org.jimos.chef", 0xDEADBEEFu));
    CHECK(jim_os_module_granted("org.jimos.halo", 0x11111111u));
    CHECK_EQ_I(jim_os_module_granted_caps("org.jimos.halo", 0x11111111u), JIM_MODFILE_CAPS_ASKED); /* all of them */
    CHECK(!jim_os_module_granted("com.example.notes", 0x0123ABCDu)); /* capabilities aren't privileges */
    CHECK_EQ_I(jim_os_module_granted_caps("com.example.notes", 0x0123ABCDu), storage | screen_set);
    CHECK_EQ_I(jim_os_module_granted_caps("com.example.notes", 0x0123ABCEu), 0); /* another file of that id: none */
    CHECK_EQ_I(jim_os_module_granted_caps("com.example.one", 0x22222222u), storage);
    CHECK_EQ_I(jim_os_module_granted_caps("com.example.odd", 0x33333333u), storage);
    CHECK(!jim_os_module_granted("com.example.none", 0x44444444u)); /* words, none known: nothing, not privileges */
    CHECK_EQ_I(jim_os_module_granted_caps("com.example.none", 0x44444444u), 0);
    CHECK_EQ_I(jim_os_module_granted_caps("com.example.never", 1u), 0);
    CHECK(!jim_privilege_granted_id("com.example.one"));
    CHECK_EQ_I(jim_privilege_caps_id("com.example.one"), storage);

    /* granted from the core: added to what the file has; an Open or unknown bit is left out */
    CHECK_EQ_I(jim_os_module_grant_caps("com.example.one", 0x22222222u, screen_set | JIM_MODFILE_CAP_TRANSPORT | 1u), 0);
    CHECK_EQ_I(jim_os_module_granted_caps("com.example.one", 0x22222222u), storage | screen_set);
    CHECK(!jim_os_module_granted("com.example.one", 0x22222222u));
    /* a new file of that id: what the old one had is gone, only what this one is granted */
    CHECK_EQ_I(jim_os_module_grant_caps("com.example.one", 0x55555555u, screen_set), 0);
    CHECK_EQ_I(jim_os_module_granted_caps("com.example.one", 0x22222222u), 0);
    CHECK_EQ_I(jim_os_module_granted_caps("com.example.one", 0x55555555u), screen_set);
    /* privileges on top: everything; and a later capability changes nothing */
    CHECK_EQ_I(jim_os_module_grant("com.example.one", 0x55555555u), 0);
    CHECK(jim_os_module_granted("com.example.one", 0x55555555u));
    CHECK_EQ_I(jim_os_module_grant_caps("com.example.one", 0x55555555u, storage), 0);
    CHECK(jim_os_module_granted("com.example.one", 0x55555555u));
    CHECK_EQ_I(jim_os_module_grant_caps("com.example.new", 7u, 0), 0); /* nothing granted: no line */
    CHECK_EQ_I(jim_privilege_caps_id("com.example.new"), 0);
    CHECK_EQ_I(jim_os_module_revoke("com.example.notes"), 0);
    CHECK_EQ_I(jim_os_module_granted_caps("com.example.notes", 0x0123ABCDu), 0);

    /* written and read back the same: the old format's line now says privileged */
    static char out[2048];
    const uint32_t n = jim_privilege_text(out, sizeof out);
    int said = 0;
    for (uint32_t i = 0; i + 34u <= n; i++) {
        const char *want = "deadbeef org.jimos.chef privileged\n";
        uint32_t k = 0;
        while (want[k] && out[i + k] == want[k]) {
            k++;
        }
        said |= !want[k];
    }
    CHECK(said);
    /* what a JimOS before E273 makes of the file (it reads a line that starts with a CRC as privileges, and nothing
     * after the id): no line of capabilities starts with one */
    for (uint32_t i = 0; i < n; i++) {
        if (i == 0 || out[i - 1u] == '\n') {
            uint32_t end = i, hex = 0;
            while (end < n && out[end] != '\n') {
                end++;
            }
            while (i + hex < end && ((out[i + hex] >= '0' && out[i + hex] <= '9') ||
                                     (out[i + hex] >= 'a' && out[i + hex] <= 'f'))) {
                hex++;
            }
            if (hex == 8u) { /* such a line ends in "privileged" */
                CHECK(end - i > 11u && out[end - 10u] == 'p' && out[end - 1u] == 'd');
            }
        }
    }
    jim_privilege_reset();
    CHECK_EQ_I(jim_privilege_parse(out, n), 4);
    CHECK(jim_os_module_granted("org.jimos.chef", 0xDEADBEEFu));
    CHECK(jim_os_module_granted("com.example.one", 0x55555555u));
    CHECK_EQ_I(jim_os_module_granted_caps("com.example.odd", 0x33333333u), storage);
    CHECK_EQ_I(jim_os_module_granted_caps("com.example.none", 0x44444444u), 0);
    CHECK(!jim_os_module_granted("com.example.none", 0x44444444u)); /* granted nothing stays nothing when rewritten */

    /* the names */
    CHECK(jim_os_capability_name(storage) && jim_os_capability_name(storage)[0] == 's');
    CHECK(!jim_os_capability_name(0x1u));
    CHECK(!jim_os_capability_name(0x80000000u));
    jim_privilege_reset();
}

#define W 64
#define H 48
static uint16_t lw[4096];
static jim_list list;
static jim_rgb565 pixels[W * H], again[W * H];
static _Alignas(32) uint8_t work[96 * 1024];

static jim_canvas pixel_canvas(jim_rgb565 *px)
{
    for (int i = 0; i < W * H; i++) {
        px[i] = 0;
    }
    return (jim_canvas){ px, W, H, W, 0, 0, 0 };
}

/* What a module draws: a fill over everything, a text, a stroke, an image. */
static void scene(const jim_canvas *c)
{
    static const jim_rgb565 image[4] = { 0x1111, 0x2222, 0x3333, 0x4444 };
    jim_fill(c, 0, 0, W, H, 0xF800);
    jim_text(c, 2, 2, 1, "hi", 0xFFFF);
    static int16_t pw[32];
    jim_path p;
    jim_path_begin(&p, pw, 32);
    jim_move(&p, 0, 0);
    jim_line_to(&p, W * JIM_SUB, H * JIM_SUB);
    jim_style st = JIM_STYLE(0x07E0);
    jim_stroke(c, &p, &st);
    st.width = 6 * JIM_SUB; /* a wide one: the filler's band and cells */
    jim_stroke(c, &p, &st);
    jim_image(c, image, 2, 30, 30, 2, 2);
}

static jim_canvas recorded(jim_rect allowed)
{
    jim_canvas c = jim_list_canvas(&list, lw, 4096, W, H);
    CHECK_EQ_I(jim_list_clip_to(&list, allowed), 0);
    return c;
}

static void lists_checked(void)
{
    const jim_rect allowed = { 10, 8, 40, 30 };
    jim_canvas c = recorded(allowed);
    scene(&c);
    CHECK_EQ_I(jim_list_check(&list, lw, 4096, allowed, jim_isolate_readable), 0);
    jim_canvas px = pixel_canvas(pixels);
    jim_list_play(&list, &px);
    int inside = 0, outside = 0;
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            const int in = x >= allowed.x0 && x < allowed.x1 && y >= allowed.y0 && y < allowed.y1;
            inside += in && pixels[y * W + x] != 0;
            outside += !in && pixels[y * W + x] != 0;
        }
    }
    CHECK_EQ_I(outside, 0); /* nothing past its area */
    CHECK_EQ_I(inside, 30 * 22);

    /* A clip it writes itself is clamped too: its canvas widened, it still draws only inside */
    c = recorded(allowed);
    c.x0 = -100, c.width = 1000;
    jim_fill(&c, 0, 0, W, H, 0xF800);
    CHECK_EQ_I(jim_list_check(&list, lw, 4096, allowed, jim_isolate_readable), 0);
    px = pixel_canvas(pixels);
    jim_list_play(&list, &px);
    CHECK(pixels[0] == 0 && pixels[9 * W + 11] == 0xF800);

    /* Refused: a call of no kind, no clip first, an unreadable image, a length past the list */
    c = recorded(allowed);
    jim_fill(&c, 0, 0, W, H, 0xF800);
    lw[list.used - 7u] = 0x77u;
    CHECK_EQ_I(jim_list_check(&list, lw, 4096, allowed, jim_isolate_readable), -1);
    c = jim_list_canvas(&list, lw, 4096, W, H);
    jim_fill(&c, 0, 0, W, H, 0xF800);
    CHECK_EQ_I(jim_list_check(&list, lw, 4096, allowed, jim_isolate_readable), -1);
    c = recorded(allowed);
    jim_image(&c, 0, 2, 12, 12, 2, 2);
    CHECK_EQ_I(jim_list_check(&list, lw, 4096, allowed, jim_isolate_readable), -1);
    c = recorded(allowed);
    jim_fill(&c, 0, 0, W, H, 0xF800);
    lw[list.used - 7u + 1u] = 4000u;
    CHECK_EQ_I(jim_list_check(&list, lw, 4096, allowed, jim_isolate_readable), -1);
    c = recorded(allowed);
    jim_fill(&c, 0, 0, W, H, 0xF800);
    list.used = 100000u; /* more than it has: cut to its room, then the calls read as they are */
    CHECK_EQ_I(jim_list_check(&list, lw, 4096, allowed, jim_isolate_readable), -1);

    /* Appended: its calls after the frame's, its clip the frame's last */
    static uint16_t frame_words[4096];
    jim_list frame;
    jim_canvas f = jim_list_canvas(&frame, frame_words, 4096, W, H);
    jim_fill(&f, 0, 0, 4, 4, 0x001F);
    c = recorded(allowed);
    jim_fill(&c, 0, 0, W, H, 0xF800);
    const uint32_t joined = frame.used;
    lw[0] = 0x77u; /* a bad one first: refused, the frame's list as it was */
    CHECK_EQ_I(jim_list_join(&frame, lw, list.used, allowed, jim_isolate_readable), -1);
    CHECK_EQ_I((int)frame.used, (int)joined);
    c = recorded(allowed);
    jim_fill(&c, 0, 0, W, H, 0xF800);
    CHECK_EQ_I(jim_list_join(&frame, lw, list.used, allowed, jim_isolate_readable), 0);
    jim_fill(&f, 50, 0, 54, 4, 0x001F); /* the frame's own canvas again: its clip written back */
    px = pixel_canvas(pixels);
    jim_list_play(&frame, &px);
    CHECK(pixels[0] == 0x001F && pixels[50] == 0x001F && pixels[9 * W + 11] == 0xF800 && pixels[20] == 0);
}

/* The library's working state in another place draws the same pixels; the kit's record there merges back. */
static void work_moved(void)
{
    jim_canvas px = pixel_canvas(pixels);
    scene(&px);
    CHECK_EQ_I(jim_path_work_use(work, 100), -1);
    CHECK_EQ_I(jim_path_work_use(work, sizeof work), 0);
    jim_canvas px2 = pixel_canvas(again);
    scene(&px2);
    CHECK_EQ_I(jim_path_work_use(0, 0), 0);
    int same = 1;
    for (int i = 0; i < W * H; i++) {
        same &= pixels[i] == again[i];
    }
    CHECK(same);

    static _Alignas(32) uint8_t ui[32 * 1024];
    CHECK(jim_ui_work_bytes() <= sizeof ui);
    jim_ui_set_recording(1);
    jim_ui_begin();
    jim_ui_note("core", "c", 0, 0, 1, 1);
    jim_ui_work_use(ui);
    jim_ui_note("moved", "it", 1, 2, 3, 4);
    CHECK(jim_ui_find("core") == 0);
    jim_ui_work_use(0);
    CHECK(jim_ui_find("moved") == 0);
    jim_ui_work_merge(ui);
    const jim_ui_item *item = jim_ui_find("moved");
    CHECK(item && item->value[0] == 'i' && item->x == 1 && item->h == 4);
    CHECK(jim_ui_find("core") != 0);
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
    RUN(capabilities_granted);
    RUN(lists_checked);
    RUN(work_moved);
    RUN(paths_checked);
    return test_summary();
}
