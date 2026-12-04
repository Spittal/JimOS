/* The settings' storage page (core/os/src/storage_page.c): the breakdown's arithmetic (the parts add up to the whole,
 * JimOS's part at least its files, the album's big file counted as the album, no stock area), MB as shown, and the
 * page's record. */
#include "../core/os/src/storage_page.h"
#include "support/test.h"

#define BLOCK (128u * 1024u)

static jim_rgb565 pixels[320 * 160];
static const jim_canvas screen = { pixels, 320, 160, 320, 0, 0 };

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

/* A unit's numbers (E119): 3,964 blocks, about 3,139 TE's, 268 retired, JimOS's a few. */
static jim_storage_info unit(uint32_t jimos_blocks)
{
    const uint32_t area = 4096u - 132u, stock = 3139u, bad = 268u;
    jim_storage_info i = { 0 };
    i.area_bytes = area * BLOCK;
    i.stock_bytes = stock * BLOCK;
    i.bad_bytes = bad * BLOCK;
    i.jimos_bytes = jimos_blocks * BLOCK;
    i.free_bytes = (area - stock - bad - jimos_blocks) * BLOCK;
    i.reserve_bytes = 32u * BLOCK;
    i.block_bytes = BLOCK;
    i.store_capacity = 6u << 20;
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
    CHECK(shows(3964u * BLOCK, "495.5 MB")); /* the stock area */
    CHECK(shows(3139u * BLOCK, "392.4 MB"));
    CHECK(shows(0xFFFFFFFFu, "4096.0 MB")); /* the largest: no overflow */
}

static void test_states(void)
{
    jim_storage_view v;
    const jim_storage_use none = { 0 };
    jim_storage_view_of(0, &none, 0, -1, &v);
    CHECK_EQ_I(v.state, JIM_STORAGE_NONE);
    CHECK_EQ_I(sum(&v), 0);
    jim_storage_info i = unit(4);
    i.ready = 0;
    i.simulated = 1;
    jim_storage_view_of(&i, &none, 0, -1, &v);
    CHECK_EQ_I(v.state, JIM_STORAGE_READING);
    CHECK_EQ_I(v.simulated, 1);
    CHECK_EQ_I(v.whole, 0);
}

static void test_area(void)
{
    jim_storage_view v;
    /* JimOS's 40 blocks: samples, presets, the setup in the store; the album a big file the store doesn't list */
    jim_storage_info i = unit(40);
    i.store_used = 1200000u;
    i.streamed_bytes = 3000000u;
    const jim_storage_use use = { 1000000u, 150000u, 0u, 50000u };
    jim_storage_view_of(&i, &use, 0, -1, &v);
    CHECK_EQ_I(v.state, JIM_STORAGE_READY);
    CHECK_EQ_I(v.whole, 3964u * BLOCK);
    CHECK_EQ_I(sum(&v), v.whole);
    CHECK_EQ_I(v.parts[JIM_STORAGE_STOCK], 3139u * BLOCK);
    CHECK_EQ_I(v.parts[JIM_STORAGE_BAD], 268u * BLOCK);
    CHECK_EQ_I(v.parts[JIM_STORAGE_FREE], (3964u - 3139u - 268u - 40u) * BLOCK); /* as the platform counts it */
    CHECK_EQ_I(v.parts[JIM_STORAGE_ALBUM], 3000000u);
    CHECK_EQ_I(v.parts[JIM_STORAGE_SAMPLES], 1000000u);
    CHECK_EQ_I(v.parts[JIM_STORAGE_SOUNDS], 150000u);
    CHECK_EQ_I(v.parts[JIM_STORAGE_SETUP], 50000u);
    CHECK_EQ_I(v.parts[JIM_STORAGE_OTHER], 40u * BLOCK - 4200000u); /* the blocks' room not holding these files */
    CHECK_EQ_I(v.reserve, 32u * BLOCK);
    CHECK_EQ_I(v.store_used, 1200000u);
    CHECK_EQ_I(v.store_capacity, 6u << 20);

    /* files the store holds but hasn't saved yet (JimOS's blocks fewer than its files): JimOS's part is its files,
     * the free part smaller by as much, the whole the same */
    i = unit(1);
    jim_storage_view_of(&i, &use, 0, -1, &v);
    CHECK_EQ_I(sum(&v), 3964u * BLOCK);
    CHECK_EQ_I(v.parts[JIM_STORAGE_OTHER], 0);
    CHECK_EQ_I(v.parts[JIM_STORAGE_FREE], (3964u - 3139u - 268u) * BLOCK - 1200000u);

    /* nearly full: the reserve is never more than what's free */
    i = unit(3964u - 3139u - 268u - 10u);
    jim_storage_view_of(&i, &use, 0, -1, &v);
    CHECK_EQ_I(v.parts[JIM_STORAGE_FREE], 10u * BLOCK);
    CHECK_EQ_I(v.reserve, 10u * BLOCK);
    CHECK_EQ_I(sum(&v), v.whole);
}

/* No stock area (an image without it): the bar spans the small-file store. */
static void test_store_alone(void)
{
    jim_storage_view v;
    jim_storage_info i = { 0 };
    i.ready = 1;
    i.store_capacity = 6u << 20;
    i.store_used = 1300000u;
    const jim_storage_use use = { 1000000u, 200000u, 0u, 0u };
    jim_storage_view_of(&i, &use, 0, -1, &v);
    CHECK_EQ_I(v.whole, 6u << 20);
    CHECK_EQ_I(sum(&v), v.whole);
    CHECK_EQ_I(v.parts[JIM_STORAGE_STOCK], 0);
    CHECK_EQ_I(v.parts[JIM_STORAGE_BAD], 0);
    CHECK_EQ_I(v.parts[JIM_STORAGE_OTHER], 100000u);
    CHECK_EQ_I(v.parts[JIM_STORAGE_FREE], (6u << 20) - 1300000u);
    CHECK_EQ_I(v.reserve, 0);
}

static const char *recorded(const char *name)
{
    const jim_ui_item *item = jim_ui_find(name);
    return item ? item->value : "";
}

/* The stock firmware's items: largest first, the rest of its blocks beyond them; the rows in order, each saying what
 * it is (an item's row its index: where a remove action attaches). */
static void test_items(void)
{
    jim_storage_view v;
    jim_storage_info i = unit(40);
    const jim_storage_use use = { 0 };
    static const jim_storage_item items[] = { { "OP1_vdk.ldr", 2202009u }, { "cmel_gamma.dat", 1024u },
                                              { "content", 346240000u }, { "mod", 12582912u }, { "user", 0u } };
    jim_storage_view_of(&i, &use, items, 5, &v);
    CHECK_EQ_I(v.items, 5);
    CHECK(jim_str_equal(v.item[0].name, "content"));
    CHECK(jim_str_equal(v.item[1].name, "mod"));
    CHECK(jim_str_equal(v.item[2].name, "OP1_vdk.ldr"));
    CHECK(jim_str_equal(v.item[3].name, "cmel_gamma.dat"));
    CHECK(jim_str_equal(v.item[4].name, "user"));
    CHECK_EQ_I(v.stock_rest, 3139u * BLOCK - (2202009u + 1024u + 346240000u + 12582912u));
    CHECK_EQ_I(v.parts[JIM_STORAGE_STOCK], 3139u * BLOCK); /* one part of the bar */

    /* stock, 5 items, the rest; jimos and its 5 kinds; free, bad, total, store */
    CHECK_EQ_I(jim_storage_page_rows(&v), 1 + 5 + 1 + 1 + 5 + 4);
    jim_storage_row r;
    CHECK_EQ_I(jim_storage_page_row(&v, 0, &r), 0);
    CHECK_EQ_I(r.kind, JIM_STORAGE_ROW_STOCK);
    CHECK(jim_str_equal(r.value, "392.4 MB"));
    CHECK_EQ_I(jim_storage_page_row(&v, 1, &r), 0);
    CHECK_EQ_I(r.kind, JIM_STORAGE_ROW_ITEM);
    CHECK_EQ_I(r.item, 0);
    CHECK(jim_str_equal(r.name, "/content") && jim_str_equal(r.key, "item.content"));
    CHECK(jim_str_equal(r.value, "330.2 MB"));
    CHECK_EQ_I(jim_storage_page_row(&v, 6, &r), 0);
    CHECK_EQ_I(r.kind, JIM_STORAGE_ROW_REST);
    CHECK_EQ_I(jim_storage_page_row(&v, 7, &r), 0);
    CHECK_EQ_I(r.kind, JIM_STORAGE_ROW_JIMOS);
    CHECK(jim_str_equal(r.value, "5.0 MB")); /* its 40 blocks */
    CHECK_EQ_I(jim_storage_page_row(&v, 13, &r), 0);
    CHECK(jim_str_equal(r.key, "free"));
    CHECK_EQ_I(jim_storage_page_row(&v, 16, &r), 0);
    CHECK_EQ_I(r.kind, JIM_STORAGE_ROW_STORE);
    CHECK_EQ_I(jim_storage_page_row(&v, 17, &r), -1);

    /* not known: one row says so */
    jim_storage_view_of(&i, &use, 0, -1, &v);
    CHECK_EQ_I(jim_storage_page_rows(&v), 1 + 1 + 1 + 5 + 4);
    CHECK_EQ_I(jim_storage_page_row(&v, 1, &r), 0);
    CHECK_EQ_I(r.kind, JIM_STORAGE_ROW_UNKNOWN);

    /* no stock area: no stock rows, no bad blocks */
    jim_storage_info alone = { 0 };
    alone.ready = 1;
    alone.store_capacity = 6u << 20;
    jim_storage_view_of(&alone, &use, items, 5, &v);
    CHECK_EQ_I(v.items, -1);
    CHECK_EQ_I(jim_storage_page_rows(&v), 1 + 5 + 1 + 2);
}

/* The page's record: the rows shown, the selected one, the bar's widths across the safe area's width. */
static void test_draw(void)
{
    jim_storage_view v;
    jim_storage_info i = unit(40);
    i.store_used = 1200000u;
    i.streamed_bytes = 3000000u;
    const jim_storage_use use = { 1000000u, 150000u, 0u, 50000u };
    jim_storage_view_of(&i, &use, 0, -1, &v);
    const jim_rect safe = { 0, 0, 317, 147 };
    jim_ui_set_safe(safe);
    jim_ui_begin();
    jim_storage_page_draw(&screen, &v, 0);
    CHECK(jim_str_equal(recorded("storage"), "ready"));
    CHECK(jim_str_equal(recorded("storage.rows"), "12"));
    CHECK(jim_str_equal(recorded("storage.selected"), "stock firmware"));
    CHECK(jim_str_equal(recorded("storage.stock"), "392.4 MB"));
    CHECK(jim_str_equal(recorded("storage.stock.items"), "unknown"));
    CHECK(jim_str_equal(recorded("storage.album"), "2.9 MB"));
    CHECK(jim_ui_find("storage.store") == 0); /* below: scrolled to */
    jim_ui_begin();
    jim_storage_page_draw(&screen, &v, 11);
    CHECK(jim_str_equal(recorded("storage.selected"), "small files"));
    CHECK(jim_str_equal(recorded("storage.total"), "495.5 MB"));
    CHECK(jim_str_equal(recorded("storage.store"), "1.1/6.0 MB"));
    CHECK(jim_ui_find("storage.stock") == 0);
    jim_ui_begin();
    jim_storage_page_draw(&screen, &v, 0);
    int width = 0;
    static const char *const bars[] = { "storage.bar.stock", "storage.bar.samples", "storage.bar.sounds",
                                        "storage.bar.album", "storage.bar.setup",   "storage.bar.other",
                                        "storage.bar.free",  "storage.bar.bad" };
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
    RUN(test_area);
    RUN(test_store_alone);
    RUN(test_items);
    RUN(test_draw);
    return test_summary();
}
