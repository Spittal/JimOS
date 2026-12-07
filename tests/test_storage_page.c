/* The settings' storage page (core/os/src/storage_page.c, ADR 0011): the breakdown's arithmetic (the parts add up to
 * the whole, the used part at least the files), MB as shown, and the page's record. */
#include "../core/os/src/storage_page.h"
#include "support/test.h"

#define BLOCK (128u * 1024u)

static jim_rgb565 pixels[320 * 160];
static const jim_canvas screen = { pixels, 320, 160, 320, 0, 0, 0 };

static int shows(uint32_t bytes, const char *want)
{
    char got[16];
    jim_storage_format_mb(bytes, got, (int)sizeof got);
    if (!jim_str_equal(got, want)) {
        test_print("     got \"");
        test_print(got);
        test_print("\", want \"");
        test_print(want);
        test_print("\"\n");
        return 0;
    }
    return 1;
}

static uint32_t sum(const jim_storage_view *v)
{
    uint32_t n = 0;
    for (unsigned i = 0; i < JIM_STORAGE_PARTS; i++) {
        n += v->parts[i];
    }
    return n;
}

/* A unit's numbers (E119): 3,964 blocks, 268 retired, `used` blocks in use. */
static jim_storage_info unit(uint32_t used)
{
    const uint32_t area = 4096u - 132u, bad = 268u;
    jim_storage_info i = { 0 };
    i.total_bytes = (area - bad) * BLOCK;
    i.bad_bytes = bad * BLOCK;
    i.free_bytes = (area - bad - used) * BLOCK;
    i.reserve_bytes = 32u * BLOCK;
    i.ready = 1;
    return i;
}

static void test_format(void)
{
    CHECK(shows(0, "0 MB"));
    CHECK(shows(1, "<0.1 MB"));
    CHECK(shows(50u * 1024u, "<0.1 MB"));  /* 0.049 */
    CHECK(shows(52u * 1024u, "0.1 MB"));   /* 0.051 rounds up */
    CHECK(shows(1u << 20, "1.0 MB"));
    CHECK(shows(6u << 20, "6.0 MB"));
    CHECK(shows(3964u * BLOCK, "495.5 MB")); /* the storage area */
    CHECK(shows(3139u * BLOCK, "392.4 MB"));
    CHECK(shows(0xFFFFFFFFu, "4096.0 MB")); /* the largest: no overflow */
}

static void test_states(void)
{
    jim_storage_view v;
    const jim_storage_use none = { 0 };
    jim_storage_view_of(0, &none, &v);
    CHECK_EQ_I(v.state, JIM_STORAGE_NONE);
    CHECK_EQ_I(sum(&v), 0);
    jim_storage_info i = unit(4);
    i.ready = 0;
    i.simulated = 1;
    jim_storage_view_of(&i, &none, &v);
    CHECK_EQ_I(v.state, JIM_STORAGE_READING);
    CHECK_EQ_I(v.simulated, 1);
    CHECK_EQ_I(v.whole, 0);
}

static void test_parts(void)
{
    jim_storage_view v;
    jim_storage_info i = unit(3180);
    const jim_storage_use use = { 1000000u, 150000u, 3000000u, 50000u };
    jim_storage_view_of(&i, &use, &v);
    CHECK_EQ_I(v.state, JIM_STORAGE_READY);
    CHECK_EQ_I(v.whole, 3964u * BLOCK);
    CHECK_EQ_I(sum(&v), v.whole);
    CHECK_EQ_I(v.parts[JIM_STORAGE_BAD], 268u * BLOCK);
    CHECK_EQ_I(v.parts[JIM_STORAGE_FREE], (3964u - 268u - 3180u) * BLOCK);
    CHECK_EQ_I(v.parts[JIM_STORAGE_ALBUM], 3000000u);
    CHECK_EQ_I(v.parts[JIM_STORAGE_SAMPLES], 1000000u);
    CHECK_EQ_I(v.parts[JIM_STORAGE_OTHER], 3180u * BLOCK - 4200000u); /* every other file, old copies */
    CHECK_EQ_I(v.reserve, 32u * BLOCK);

    /* files queued, not yet out of the free part: used is at least the files, the whole the same */
    i = unit(1);
    jim_storage_view_of(&i, &use, &v);
    CHECK_EQ_I(sum(&v), 3964u * BLOCK);
    CHECK_EQ_I(v.parts[JIM_STORAGE_OTHER], 0);
    CHECK_EQ_I(v.parts[JIM_STORAGE_FREE], (3964u - 268u) * BLOCK - 4200000u);

    /* nearly full: the reserve is never more than what's free */
    i = unit(3964u - 268u - 10u);
    jim_storage_view_of(&i, &use, &v);
    CHECK_EQ_I(v.parts[JIM_STORAGE_FREE], 10u * BLOCK);
    CHECK_EQ_I(v.reserve, 10u * BLOCK);
    CHECK_EQ_I(sum(&v), v.whole);
}

static const char *recorded(const char *name)
{
    const jim_ui_item *item = jim_ui_find(name);
    return item ? item->value : "";
}

/* The rows in order, each saying what it is; the page's record: the rows shown, the selected one, the bar's widths
 * across the safe area's width. */
static void test_draw(void)
{
    jim_storage_view v;
    jim_storage_info i = unit(3180);
    const jim_storage_use use = { 1000000u, 150000u, 3000000u, 50000u };
    jim_storage_view_of(&i, &use, &v);
    CHECK_EQ_I(jim_storage_page_rows(&v), 9);
    jim_storage_row r;
    CHECK_EQ_I(jim_storage_page_row(&v, 0, &r), 0);
    CHECK_EQ_I(r.kind, JIM_STORAGE_ROW_USED);
    CHECK(jim_str_equal(r.value, "397.5 MB"));
    CHECK_EQ_I(jim_storage_page_row(&v, 8, &r), 0);
    CHECK_EQ_I(r.kind, JIM_STORAGE_ROW_TOTAL);
    CHECK_EQ_I(jim_storage_page_row(&v, 9, &r), -1);
    const jim_rect safe = { 0, 0, 317, 147 };
    jim_ui_set_safe(safe);
    jim_ui_begin();
    jim_storage_page_draw(&screen, &v, 0);
    CHECK(jim_str_equal(recorded("storage"), "ready"));
    CHECK(jim_str_equal(recorded("storage.rows"), "9"));
    CHECK(jim_str_equal(recorded("storage.selected"), "used"));
    CHECK(jim_str_equal(recorded("storage.album"), "2.9 MB"));
    jim_ui_begin();
    jim_storage_page_draw(&screen, &v, 8);
    CHECK(jim_str_equal(recorded("storage.selected"), "total"));
    CHECK(jim_str_equal(recorded("storage.total"), "495.5 MB"));
    jim_ui_begin();
    jim_storage_page_draw(&screen, &v, 0);
    int width = 0;
    static const char *const bars[] = { "storage.bar.samples", "storage.bar.sounds", "storage.bar.album",
                                        "storage.bar.setup",   "storage.bar.other",  "storage.bar.free",
                                        "storage.bar.bad" };
    for (unsigned k = 0; k < sizeof bars / sizeof bars[0]; k++) {
        const char *w = recorded(bars[k]);
        int n = 0;
        for (; *w >= '0' && *w <= '9'; w++) {
            n = n * 10 + (*w - '0');
        }
        CHECK(n >= 1); /* every part with any bytes shows */
        width += n;
    }
    CHECK_EQ_I(width, 317 - 2 * JIM_UI_MARGIN); /* together, the whole bar */

    v.state = JIM_STORAGE_READING;
    jim_ui_begin();
    jim_storage_page_draw(&screen, &v, 0);
    CHECK(jim_str_equal(recorded("storage"), "reading"));
    CHECK(jim_str_equal(recorded("empty"), "reading storage"));
    CHECK(jim_ui_find("storage.free") == 0);
}

int main(void)
{
    RUN(test_format);
    RUN(test_states);
    RUN(test_parts);
    RUN(test_draw);
    return test_summary();
}
