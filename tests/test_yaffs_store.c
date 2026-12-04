/* The RAM store kept in the stock storage area (platform/op1/src/yaffs_store.c, M7): the migration from region A
 * (retired once), a reboot loading it back, changes and removals saved with the old snapshot removed and collected,
 * a write during the load kept (merged), a save cut by a power cut (the previous snapshot loads), a save abandoned
 * when the store changes under it. Over a NAND in memory. */
#include "jim/hal.h"
#include "store_ram.h"
#include "support/test.h"
#include "yaffs_store.h"

#define PAGE 2048u
#define SPARE 64u
#define PAGES 64u
#define HELD 16u

static uint8_t nand[HELD][PAGES][PAGE + SPARE];
static uint8_t index_memory[1u << 20];
static uint8_t store_memory[64u * 1024u];
static int ops_left = -1, retires;
static uint32_t now;

uint32_t jim_hal_cycles(void)
{
    return 0;
}

uint32_t jim_hal_cycles_hz(void)
{
    return 400000000u;
}

void jim_hal_log(jim_log_level level, const char *module, const char *text)
{
    (void)level, (void)module, (void)text;
}

static int read_page(void *ctx, uint32_t block, uint32_t page, uint32_t column, uint8_t *out, uint32_t n)
{
    (void)ctx;
    if (block < JIM_YAFFS_FIRST_BLOCK || block >= JIM_YAFFS_BLOCKS || page >= PAGES || column + n > PAGE + SPARE) {
        return -1;
    }
    for (uint32_t i = 0; i < n; i++) {
        out[i] = block < JIM_YAFFS_FIRST_BLOCK + HELD ? nand[block - JIM_YAFFS_FIRST_BLOCK][page][column + i] : 0xFFu;
    }
    return 0;
}

static int flash_erase(void *ctx, uint32_t block)
{
    (void)ctx;
    if (block < JIM_YAFFS_FIRST_BLOCK || block >= JIM_YAFFS_FIRST_BLOCK + HELD || ops_left == 0) {
        return -1;
    }
    ops_left -= ops_left > 0;
    for (uint32_t p = 0; p < PAGES; p++) {
        for (uint32_t i = 0; i < PAGE + SPARE; i++) {
            nand[block - JIM_YAFFS_FIRST_BLOCK][p][i] = 0xFFu;
        }
    }
    return 0;
}

static int flash_program(void *ctx, uint32_t block, uint32_t page, const uint8_t *data, const uint8_t *spare)
{
    (void)ctx;
    if (block < JIM_YAFFS_FIRST_BLOCK || block >= JIM_YAFFS_FIRST_BLOCK + HELD || ops_left == 0) {
        return -1;
    }
    ops_left -= ops_left > 0;
    uint8_t *p = nand[block - JIM_YAFFS_FIRST_BLOCK][page];
    for (uint32_t i = 0; i < PAGE + SPARE; i++) {
        if (p[i] != 0xFFu) {
            return -1;
        }
    }
    for (uint32_t i = 0; i < PAGE; i++) {
        p[i] = data[i];
    }
    for (uint32_t i = 0; i < SPARE; i++) {
        p[PAGE + i] = spare[i];
    }
    return 0;
}

static int retire(void)
{
    retires++;
    return 0;
}

/* A start: the RAM store as region A left it (`with`: two files), then the store begun. */
static void start(int with)
{
    jim_op1_store_init(store_memory, sizeof store_memory);
    if (with) {
        CHECK_EQ_I(jim_hal_store_write("sounds/synth/a.jsnd", "aaaa", 4, 0, 0), 0);
        CHECK_EQ_I(jim_hal_store_write("samples/b.wav", store_memory + 40000, 3000, 0, 0), 0);
    }
    CHECK_EQ_I(jim_op1_yaffs_store_begin(read_page, (jim_yaffs_flash){ flash_erase, flash_program, 0 }, index_memory,
                                         sizeof index_memory, retire),
               0);
}

/* Ticks (50 ms each) until loaded and nothing left to save, or `steps` ticks. */
static void run(unsigned steps)
{
    unsigned quiet = 0; /* ticks in a row ready and not saving: past the 2 s a save waits for */
    for (unsigned i = 0; i < (steps ? steps : 200000u); i++) {
        now += 50u;
        jim_op1_yaffs_store_tick(now);
        quiet = jim_op1_yaffs_store_state() == JIM_YAFFS_STORE_READY && !jim_op1_yaffs_store_saving() ? quiet + 1u : 0;
        if (!steps && quiet > 60u) {
            break;
        }
    }
}

static int has(const char *path, const char *want, uint32_t n)
{
    static uint8_t back[4096];
    if (jim_hal_store_read(path, 0, back, sizeof back) != (int32_t)n) {
        return 0;
    }
    int same = 1;
    for (uint32_t i = 0; i < n; i++) {
        same &= back[i] == (uint8_t)want[i];
    }
    return same;
}

static uint32_t snapshots(void)
{
    const jim_yaffs *fs = jim_op1_yaffs_store_fs();
    const uint32_t dir = jim_yaffs_lookup(fs, "/jimos");
    uint32_t n = 0;
    for (uint32_t i = 0; dir; i++) {
        const uint32_t e = jim_yaffs_entry(fs, dir, i);
        if (!e) {
            break;
        }
        n++;
    }
    return n;
}

static void test_store(void)
{
    for (uint32_t b = 0; b < HELD; b++) {
        for (uint32_t p = 0; p < PAGES; p++) {
            for (uint32_t i = 0; i < PAGE + SPARE; i++) {
                nand[b][p][i] = 0xFFu;
            }
        }
    }
    for (uint32_t i = 0; i < 3000u; i++) {
        store_memory[40000u + i] = (uint8_t)(i * 3u);
    }
    static char wav[3000];
    for (uint32_t i = 0; i < 3000u; i++) {
        wav[i] = (char)(uint8_t)(i * 3u);
    }

    /* the first start: no snapshot, region A's files saved there, region A retired once */
    start(1);
    run(0);
    CHECK_EQ_I(jim_op1_yaffs_store_state(), JIM_YAFFS_STORE_READY);
    CHECK_EQ_I(jim_op1_yaffs_store_saves(), 1);
    CHECK_EQ_I(retires, 1);
    CHECK_EQ_I(snapshots(), 1);

    /* a restart: region A empty now; the snapshot loads, by the fast mount (only JimOS's blocks: E127) */
    start(0);
    run(0);
    CHECK_EQ_I(jim_op1_yaffs_store_full(), 0);
    CHECK_EQ_I(jim_op1_yaffs_store_loaded(), 2);
    CHECK(has("sounds/synth/a.jsnd", "aaaa", 4));
    CHECK(has("samples/b.wav", wav, 3000));
    CHECK_EQ_I(jim_op1_yaffs_store_saves(), 0); /* nothing changed: nothing written */

    /* a change and a removal: saved, the old snapshot removed, its blocks collected */
    CHECK_EQ_I(jim_hal_store_write("sounds/synth/c.jsnd", "cc", 2, 0, 0), 0);
    CHECK_EQ_I(jim_hal_store_remove("samples/b.wav"), 0);
    run(0);
    run(4000); /* the sweep */
    CHECK_EQ_I(jim_op1_yaffs_store_saves(), 1);
    CHECK_EQ_I(snapshots(), 1);
    CHECK_EQ_I(retires, 2); /* retire asked once a start, after the first save (region A empty by then anyway) */
    start(0);
    run(0);
    CHECK(has("sounds/synth/c.jsnd", "cc", 2));
    CHECK(has("sounds/synth/a.jsnd", "aaaa", 4));
    CHECK(jim_hal_store_read("samples/b.wav", 0, store_memory + 50000, 1) < 0);

    /* TE's code writes a block (a newer sequence, no mark): the next start scans everything, loses nothing, saves
     * once to record it; the start after is fast again */
    {
        uint8_t *spare = nand[HELD - 1u][0] + PAGE;
        const uint32_t seq = 0x7FFFFFF0u;
        for (uint32_t i = 0; i < PAGE; i++) {
            nand[HELD - 1u][0][i] = 0x5A;
        }
        spare[4] = (uint8_t)seq, spare[5] = (uint8_t)(seq >> 8), spare[6] = (uint8_t)(seq >> 16),
        spare[7] = (uint8_t)(seq >> 24);
        spare[8] = 0x00, spare[9] = 0x03, spare[10] = 0, spare[11] = 0; /* object 0x300 */
        spare[12] = 1, spare[13] = 0, spare[14] = 0, spare[15] = 0;     /* its chunk 1 */
    }
    start(0);
    run(0);
    CHECK_EQ_I(jim_op1_yaffs_store_full(), 1);
    CHECK(has("sounds/synth/c.jsnd", "cc", 2) && has("sounds/synth/a.jsnd", "aaaa", 4));
    CHECK_EQ_I(jim_op1_yaffs_store_saves(), 1); /* the state recorded */
    start(0);
    run(0);
    CHECK_EQ_I(jim_op1_yaffs_store_full(), 0);
    CHECK(has("sounds/synth/c.jsnd", "cc", 2));
    CHECK_EQ_I(jim_op1_yaffs_store_saves(), 0);

    /* a write while mounting: kept, and the merged store saved */
    start(0);
    run(30);
    CHECK_EQ_I(jim_op1_yaffs_store_state(), JIM_YAFFS_STORE_MOUNTING);
    CHECK_EQ_I(jim_hal_store_write("settings/x", "new", 3, 0, 0), 0);
    run(0);
    CHECK(has("settings/x", "new", 3));
    CHECK(has("sounds/synth/c.jsnd", "cc", 2));
    CHECK_EQ_I(jim_op1_yaffs_store_saves(), 1);
    start(0);
    run(0);
    CHECK(has("settings/x", "new", 3));
    CHECK(has("sounds/synth/c.jsnd", "cc", 2));

    /* a write while loading (over the staging): the load starts again, both kept, the merged store saved */
    start(0);
    for (unsigned i = 0; i < 100000u && jim_op1_yaffs_store_state() != JIM_YAFFS_STORE_LOADING; i++) {
        run(1);
    }
    run(3); /* the header and a page read */
    CHECK_EQ_I(jim_op1_yaffs_store_state(), JIM_YAFFS_STORE_LOADING);
    CHECK_EQ_I(jim_hal_store_write("settings/v", "vvvvv", 5, 0, 0), 0);
    run(0);
    CHECK(has("settings/v", "vvvvv", 5) && has("settings/x", "new", 3) && has("sounds/synth/c.jsnd", "cc", 2));
    CHECK_EQ_I(jim_op1_yaffs_store_saves(), 1);
    start(0);
    run(0);
    CHECK(has("settings/v", "vvvvv", 5) && has("settings/x", "new", 3));

    /* a power cut during a save: the previous snapshot loads */
    CHECK_EQ_I(jim_hal_store_write("settings/y", "yy", 2, 0, 0), 0);
    ops_left = 3; /* the new snapshot's first header and a page, then the power goes */
    run(400);
    ops_left = -1;
    start(0);
    run(0);
    CHECK(has("settings/x", "new", 3));
    CHECK(jim_hal_store_read("settings/y", 0, store_memory + 50000, 1) < 0);

    /* a change during a save: that save abandoned, the next one whole */
    CHECK_EQ_I(jim_hal_store_write("settings/z", "z", 1, 0, 0), 0);
    run(42); /* quiet for 2 s, then the save under way */
    CHECK(jim_op1_yaffs_store_saving());
    CHECK_EQ_I(jim_hal_store_write("settings/w", "w", 1, 0, 0), 0);
    run(0);
    run(4000);
    start(0);
    run(0);
    CHECK(has("settings/z", "z", 1) && has("settings/w", "w", 1));
    CHECK_EQ_I(snapshots(), 1);
}

/* ADR 0010: a big file written while it grows (the album), read back in pieces; it outlives a restart; a second one
 * replaces it; a power cut mid-stream leaves the old one. */
static uint8_t body[300u * 1024u];
static uint8_t back_big[300u * 1024u];

static int read_big(const char *path, uint32_t bytes)
{
    uint32_t at = 0;
    while (at < bytes) {
        const int32_t n = jim_op1_yaffs_store_read(path, at, back_big + at, bytes - at);
        if (n <= 0) {
            return 0;
        }
        at += (uint32_t)n;
    }
    return 1;
}

static void stream_file(uint8_t seed, uint32_t bytes, int cut_after_ops)
{
    for (uint32_t i = 0; i < bytes; i++) {
        body[i] = (uint8_t)(i * 7u + seed);
    }
    const uint8_t head[44] = { 'R', 'I', 'F', 'F', seed };
    CHECK_EQ_I(jim_op1_yaffs_store_stream_begin("album/recording.wav", 44), 0);
    if (cut_after_ops >= 0) {
        ops_left = cut_after_ops;
    }
    for (uint32_t sent = 0, have = 0; sent < bytes;) { /* it grows 1 KB a pass; the platform takes what it can */
        have = have + 1024u < bytes ? have + 1024u : bytes;
        for (int again = 0; sent < have && again < 8;) { /* 0: a NAND step this pass, call again (E132) */
            const int32_t n = jim_op1_yaffs_store_stream(0, body + sent, have - sent);
            if (n < 0) {
                break;
            }
            again = n == 0 ? again + 1 : 0;
            sent += (uint32_t)n;
        }
        if (sent < have) {
            break; /* failed */
        }
        jim_op1_yaffs_store_tick(now += 1u);
    }
    for (int r = 1, k = 0; r == 1 && k < 10000; k++) {
        r = jim_op1_yaffs_store_stream_end(0, head);
    }
    ops_left = -1;
}

static void test_big(void)
{
    start(0);
    {
        jim_storage_info info;
        CHECK_EQ_I(jim_hal_storage_info(&info), 0);
        CHECK_EQ_I(info.ready, 0); /* mounting: "reading storage" */
        CHECK_EQ_I(info.area_bytes, 0);
    }
    run(0);
    stream_file(3, sizeof body, -1);
    CHECK(read_big("album/recording.wav", 44u + sizeof body));
    CHECK(back_big[0] == 'R' && back_big[4] == 3); /* the header, written last over its room */
    int same = 1;
    for (uint32_t i = 0; i + 44u < sizeof body; i++) {
        same &= back_big[44u + i] == (uint8_t)(i * 7u + 3u);
    }
    CHECK(same);
    start(0); /* a restart: still there */
    run(0);
    CHECK(read_big("album/recording.wav", 44u + 1000u) && back_big[4] == 3 && back_big[44 + 999] == (uint8_t)(999u * 7u + 3u));
    stream_file(9, 100u * 1024u, -1); /* a second recording replaces it */
    CHECK(read_big("album/recording.wav", 44u + 100u * 1024u) && back_big[4] == 9);
    CHECK_EQ_I(jim_op1_yaffs_store_read("album/recording.wav", 44u + 100u * 1024u, back_big, 16), 0); /* its end */
    { /* the settings' storage page (jim_hal_storage_info): the area's blocks add up, JimOS's (marked, in use) among
       * the 16 this NAND holds, the album's size (the older copy gone) */
        jim_storage_info info;
        CHECK_EQ_I(jim_hal_storage_info(&info), 0);
        CHECK_EQ_I(info.ready, 1);
        CHECK_EQ_I(info.simulated, 0);
        CHECK_EQ_I(info.block_bytes, PAGES * PAGE);
        CHECK_EQ_I(info.area_bytes, (JIM_YAFFS_BLOCKS - JIM_YAFFS_FIRST_BLOCK) * PAGES * PAGE);
        CHECK_EQ_I((int64_t)info.stock_bytes + info.jimos_bytes + info.free_bytes + info.bad_bytes, info.area_bytes);
        CHECK(info.jimos_bytes >= 2u * PAGES * PAGE && info.jimos_bytes + info.stock_bytes <= HELD * PAGES * PAGE);
        CHECK(info.stock_bytes <= PAGES * PAGE); /* at most the block TE's code wrote in test_store */
        CHECK_EQ_I(info.streamed_bytes, 44u + 100u * 1024u);
        CHECK_EQ_I(info.reserve_bytes, JIM_YAFFS_RESERVE * PAGES * PAGE);
        CHECK_EQ_I(info.store_capacity, sizeof store_memory);
    }
    stream_file(5, 200u * 1024u, 20); /* the power goes 20 flash operations in */
    start(0);
    run(0);
    CHECK(read_big("album/recording.wav", 44u + 1000u) && back_big[4] == 9); /* the second, whole */
}

/* ADR 0010: the flash failing mid-stream (here past the NAND in memory's 16 blocks): the stream takes no more, the end
 * fails cleanly, and the recording before it stays whole. (Storage filling up on a unit stops the stream two blocks
 * above the writer's reserve instead, so its end can close the file: the reserve can't be reached with 16 blocks.) */
static uint8_t huge[3u * 1024u * 1024u];

static void test_full(void)
{
    start(0);
    run(0);
    CHECK(read_big("album/recording.wav", 44u + 1000u) && back_big[4] == 9); /* test_big's second recording */
    for (uint32_t i = 0; i < sizeof huge; i++) {
        huge[i] = (uint8_t)(i * 13u + (i >> 12));
    }
    CHECK_EQ_I(jim_op1_yaffs_store_stream_begin("album/recording.wav", 44), 0);
    uint32_t sent = 0;
    for (int k = 0; k < 100000 && sent < sizeof huge; k++) {
        const int32_t n = jim_op1_yaffs_store_stream(0, huge + sent, sizeof huge - sent < 8192u ? sizeof huge - sent : 8192u);
        if (n < 0) {
            break;
        }
        sent += (uint32_t)n;
    }
    CHECK(sent < sizeof huge); /* it failed part way */
    const uint8_t head[44] = { 'R', 'I', 'F', 'F', 77 };
    int r = 1;
    for (int k = 0; r == 1 && k < 10000; k++) {
        r = jim_op1_yaffs_store_stream_end(0, head);
    }
    CHECK_EQ_I(r, -1);
    start(0);
    run(0);
    CHECK(read_big("album/recording.wav", 44u + 1000u) && back_big[4] == 9); /* still the old one, whole */
}

/* The settings' storage page's stock items: the stock firmware's files (written here with the writer, then their
 * blocks' JimOS mark taken off: TE's, as far as the store can tell) summed by top-level item, after a full mount;
 * kept in the store's file, so a fast start knows them; with that file gone, the next start reads everything. */
static uint32_t item_bytes(const char *want)
{
    char name[JIM_STORAGE_ITEM_NAME];
    uint32_t bytes;
    for (uint32_t i = 0; jim_hal_storage_item(i, name, sizeof name, &bytes) == 0; i++) {
        if (jim_str_equal(name, want)) {
            return bytes;
        }
    }
    return 0xFFFFFFFFu;
}

static void test_items(void)
{
    for (uint32_t b = 0; b < HELD; b++) {
        for (uint32_t p = 0; p < PAGES; p++) {
            for (uint32_t i = 0; i < PAGE + SPARE; i++) {
                nand[b][p][i] = 0xFFu;
            }
        }
    }
    {
        static jim_yaffs fs;
        static jim_yaffs_writer w;
        static uint8_t data[5000];
        CHECK_EQ_I(jim_yaffs_mount(&fs, read_page, 0, index_memory, sizeof index_memory), 0);
        jim_yaffs_writer_init(&w, &fs, (jim_yaffs_flash){ flash_erase, flash_program, 0 });
        CHECK(jim_yaffs_mkdir(&w, "/", "content") != 0);
        CHECK(jim_yaffs_mkdir(&w, "/content", "audio") != 0);
        CHECK(jim_yaffs_mkdir(&w, "/", "user") != 0);
        CHECK(jim_yaffs_create(&w, "/content/audio", "a.raw", data, 5000) != 0);
        CHECK(jim_yaffs_create(&w, "/content", "b.raw", data, 1000) != 0);
        CHECK(jim_yaffs_create(&w, "/", "OP1_vdk.ldr", data, 3000) != 0);
        for (uint32_t b = 0; b < HELD; b++) { /* TE's now */
            for (uint32_t p = 0; p < PAGES; p++) {
                nand[b][p][PAGE + 1] = nand[b][p][PAGE + 2] = nand[b][p][PAGE + 3] = 0xFFu;
            }
        }
    }
    start(1); /* no snapshot: everything read, the items known and kept */
    jim_storage_info info;
    CHECK_EQ_I(jim_hal_storage_info(&info), 0);
    CHECK_EQ_I(info.stock_items, -1); /* mounting */
    run(0);
    CHECK_EQ_I(jim_op1_yaffs_store_full(), 1);
    CHECK_EQ_I(jim_hal_storage_info(&info), 0);
    CHECK_EQ_I(info.stock_items, 3);
    CHECK_EQ_I(item_bytes("content"), 6000);
    CHECK_EQ_I(item_bytes("OP1_vdk.ldr"), 3000);
    CHECK_EQ_I(item_bytes("user"), 0); /* empty, but there */
    CHECK_EQ_I(item_bytes("jimos"), 0xFFFFFFFFu); /* JimOS's own isn't the stock firmware's */
    CHECK(info.stock_bytes >= PAGES * PAGE && info.jimos_bytes >= PAGES * PAGE);

    start(0); /* fast: the items from the store's file */
    run(0);
    CHECK_EQ_I(jim_op1_yaffs_store_full(), 0);
    CHECK_EQ_I(jim_op1_yaffs_store_saves(), 0);
    CHECK_EQ_I(jim_hal_storage_info(&info), 0);
    CHECK_EQ_I(info.stock_items, 3);
    CHECK_EQ_I(item_bytes("content"), 6000);

    CHECK_EQ_I(jim_hal_store_remove(JIM_OP1_STOCK_ITEMS_PATH), 0); /* as a store saved before this feature */
    run(0);
    start(0); /* fast, no file: not known; saved so that the next start reads everything */
    run(0);
    CHECK_EQ_I(jim_op1_yaffs_store_full(), 0);
    CHECK_EQ_I(jim_hal_storage_info(&info), 0);
    CHECK_EQ_I(info.stock_items, -1);
    CHECK_EQ_I(jim_op1_yaffs_store_saves(), 1);
    start(0);
    run(0);
    CHECK_EQ_I(jim_op1_yaffs_store_full(), 1);
    CHECK_EQ_I(jim_hal_storage_info(&info), 0);
    CHECK_EQ_I(info.stock_items, 3);
    CHECK_EQ_I(item_bytes("content"), 6000);
    start(0); /* and fast again after */
    run(0);
    CHECK_EQ_I(jim_op1_yaffs_store_full(), 0);
    CHECK_EQ_I(jim_op1_yaffs_store_saves(), 0);
    CHECK_EQ_I(item_bytes("OP1_vdk.ldr"), 3000);
}

int main(void)
{
    RUN(test_store);
    RUN(test_big);
    RUN(test_full);
    RUN(test_items);
    return test_summary();
}
