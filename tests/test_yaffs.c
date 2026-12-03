/* The YAFFS2 reader and writer (platform/op1/src/yaffs_read.c, yaffs_write.c, M7): the NFC's Hamming code, and a small filesystem laid out in
 * the format read from a unit (E119): newest copy wins by sequence number then page, deleted and truncated files,
 * a retired block and a checkpoint ignored, summaries used, single-bit errors corrected, a double one refused. */
#include "support/test.h"
#include "yaffs_read.h"
#include "yaffs_write.h"

#define PAGE 2048u
#define SPARE 64u
#define PAGES 64u
#define HELD 8u /* blocks 132-139 kept; the rest read as erased */

static uint8_t nand[HELD][PAGES][PAGE + SPARE];
static uint8_t memory[1u << 20];
static uint8_t buf[16384];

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

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

/* A page as TE's code writes it: the data, its Hamming ECC, the tags. */
static void put(uint32_t block, uint32_t page, uint32_t seq, uint32_t obj, uint32_t chunk, uint32_t bytes,
                const uint8_t *data)
{
    uint8_t *p = nand[block - JIM_YAFFS_FIRST_BLOCK][page];
    for (uint32_t i = 0; i < PAGE; i++) {
        p[i] = data ? data[i] : 0xFFu;
    }
    uint8_t *s = p + PAGE;
    for (uint32_t i = 0; i < SPARE; i++) {
        s[i] = 0xFFu;
    }
    put32(s + 4, seq);
    put32(s + 8, obj);
    put32(s + 12, chunk);
    put32(s + 16, bytes);
    for (uint32_t k = 0; k < 8u; k++) {
        uint16_t e0, e1;
        jim_yaffs_hamming(p + 256u * k, &e0, &e1);
        s[32u + 4u * k] = (uint8_t)e0;
        s[33u + 4u * k] = (uint8_t)(e0 >> 8);
        s[34u + 4u * k] = (uint8_t)e1;
        s[35u + 4u * k] = (uint8_t)(e1 >> 8);
    }
}

static void header(uint32_t block, uint32_t page, uint32_t seq, uint32_t id, uint32_t type, uint32_t parent,
                   const char *name, uint32_t size)
{
    static uint8_t h[PAGE];
    for (uint32_t i = 0; i < PAGE; i++) {
        h[i] = 0xFFu;
    }
    put32(h, type);
    put32(h + 4, parent);
    uint32_t n = 0;
    for (; name[n]; n++) {
        h[10u + n] = (uint8_t)name[n];
    }
    for (; n < 256u; n++) {
        h[10u + n] = 0;
    }
    put32(h + 292, size);
    put(block, page, seq, type << 28 | id, 0x80000000u | parent, size, h);
}

static void data(uint32_t block, uint32_t page, uint32_t seq, uint32_t id, uint32_t chunk, uint32_t bytes,
                 uint8_t fill)
{
    static uint8_t d[PAGE];
    for (uint32_t i = 0; i < PAGE; i++) {
        d[i] = i < bytes ? (uint8_t)(fill + i * 7u) : 0xFFu;
    }
    put(block, page, seq, id, chunk, bytes, d);
}

/* Page 63: the tags of pages 0-62, 12 bytes each, as TE's summary. */
static void summary(uint32_t block, uint32_t seq)
{
    static uint8_t d[PAGE];
    for (uint32_t i = 0; i < PAGE; i++) {
        d[i] = 0xFFu;
    }
    for (uint32_t p = 0; p < 63u; p++) {
        const uint8_t *s = nand[block - JIM_YAFFS_FIRST_BLOCK][p] + PAGE;
        for (uint32_t k = 0; k < 12u; k++) {
            d[12u * p + k] = s[8u + k];
        }
    }
    put(block, 63, seq, 0x10, 1, 63u * 12u, d);
}

static void test_hamming(void)
{
    uint8_t d[256] = { 0 };
    uint16_t e0, e1;
    jim_yaffs_hamming(d, &e0, &e1);
    CHECK_EQ_I(e0, 0);
    CHECK_EQ_I(e1, 0);
    for (unsigned n = 0; n < 2048u; n += 97u) { /* one bit set: ECC0 is its index, ECC1 the complement */
        d[n >> 3] = (uint8_t)(1u << (n & 7u));
        jim_yaffs_hamming(d, &e0, &e1);
        CHECK_EQ_I(e0, n);
        CHECK_EQ_I(e1, ~n & 0x7FFu);
        d[n >> 3] = 0;
    }
    for (unsigned i = 0; i < 256u; i++) {
        d[i] = (uint8_t)(i * 37u + 11u);
    }
    jim_yaffs_hamming(d, &e0, &e1);
    CHECK_EQ_I(jim_yaffs_correct(d, e0, e1), 0);
    d[100] ^= 0x10; /* one data bit: put back */
    CHECK_EQ_I(jim_yaffs_correct(d, e0, e1), 1);
    CHECK_EQ_I(d[100], (uint8_t)(100u * 37u + 11u));
    CHECK_EQ_I(jim_yaffs_correct(d, (uint16_t)(e0 ^ 0x40u), e1), 1); /* one ECC bit: the data left alone */
    CHECK_EQ_I(d[100], (uint8_t)(100u * 37u + 11u));
    d[3] ^= 0x01;
    d[200] ^= 0x80; /* two: refused */
    CHECK_EQ_I(jim_yaffs_correct(d, e0, e1), -1);
}

static void test_filesystem(void)
{
    for (uint32_t b = 0; b < HELD; b++) {
        for (uint32_t p = 0; p < PAGES; p++) {
            for (uint32_t i = 0; i < PAGE + SPARE; i++) {
                nand[b][p][i] = 0xFFu;
            }
        }
    }
    /* block 136, the oldest (sequence 999): a first version of f's chunk 3 */
    data(136, 0, 999, 258, 3, 2048, 0x33);
    /* block 132 (1000), full, with a summary: the root, dir "a", file "f" (3 chunks, 5000 bytes), file "g" */
    header(132, 0, 1000, 1, JIM_YAFFS_DIR, 1, "", 0);
    header(132, 1, 1000, 257, JIM_YAFFS_DIR, 1, "a", 0);
    header(132, 2, 1000, 258, JIM_YAFFS_FILE, 257, "f", 5000);
    data(132, 3, 1000, 258, 1, 2048, 0x10);
    data(132, 4, 1000, 258, 2, 2048, 0x20);
    data(132, 5, 1000, 258, 3, 904, 0x30);
    header(132, 6, 1000, 259, JIM_YAFFS_FILE, 1, "g", 10);
    data(132, 7, 1000, 259, 1, 10, 0x70);
    for (uint32_t p = 8; p < 63u; p++) {
        data(132, p, 1000, 260, p - 7u, 2048, (uint8_t)p); /* "h": 55 chunks */
    }
    header(133, 0, 1001, 260, JIM_YAFFS_FILE, 1, "h", 55u * 2048u);
    summary(132, 1000);
    { /* as on a unit (E120): the summary doesn't know pages 0-2 (written before a remount): zeros, ECC redone */
        uint8_t *page63 = nand[0][63];
        static uint8_t d[PAGE];
        for (uint32_t i = 0; i < PAGE; i++) {
            d[i] = page63[i];
        }
        for (uint32_t i = 0; i < 36u; i++) {
            d[i] = 0;
        }
        put(132, 63, 1000, 0x10, 1, 63u * 12u, d);
    }
    /* block 133 (1001), partly written, no summary: f's chunk 2 again, f truncated to 4500, g deleted */
    data(133, 1, 1001, 258, 2, 2048, 0x22);
    header(133, 2, 1001, 258, JIM_YAFFS_FILE, 257, "f", 4500);
    header(133, 3, 1001, 259, JIM_YAFFS_FILE, 4, "g", 10);
    /* block 134: retired after a newer f chunk 1 went in; block 135: a checkpoint claiming f's chunk 1 */
    data(134, 0, 1002, 258, 1, 2048, 0x99);
    nand[134 - JIM_YAFFS_FIRST_BLOCK][0][PAGE] = 0x00;
    data(135, 0, 0x21, 258, 1, 2048, 0x88);
    /* one bit flipped in f's chunk 1 as stored */
    nand[0][3][700] ^= 0x04;

    jim_yaffs fs;
    CHECK_EQ_I(jim_yaffs_mount(&fs, read_page, 0, memory, 4096), -1); /* too little memory */
    CHECK_EQ_I(jim_yaffs_mount(&fs, read_page, 0, memory, sizeof memory), 0);
    CHECK_EQ_I(fs.blocks_used, 3);
    CHECK_EQ_I(fs.blocks_retired, 1);
    CHECK_EQ_I(fs.blocks_checkpoint, 1);
    CHECK_EQ_I(fs.blocks_free, JIM_YAFFS_BLOCKS - JIM_YAFFS_FIRST_BLOCK - 5u);
    CHECK_EQ_I(fs.summaries, 1);
    CHECK_EQ_I(fs.summary_gaps, 3); /* pages 0-2's tags read: the root, a and f's headers found */

    const uint32_t f = jim_yaffs_lookup(&fs, "/a/f");
    CHECK_EQ_I(f, 258);
    CHECK_EQ_I(jim_yaffs_lookup(&fs, "a//f"), 258);
    CHECK_EQ_I(jim_yaffs_lookup(&fs, "/g"), 0); /* deleted */
    CHECK_EQ_I(jim_yaffs_lookup(&fs, "/a/x"), 0);
    CHECK_EQ_I(jim_yaffs_lookup(&fs, "/"), JIM_YAFFS_ROOT);
    const jim_yaffs_object *o = jim_yaffs_object_of(&fs, f);
    CHECK(o && o->size == 4500u && o->type == JIM_YAFFS_FILE);
    CHECK(o && jim_yaffs_name(&fs, o)[0] == 'f');
    CHECK_EQ_I(jim_yaffs_entry(&fs, JIM_YAFFS_ROOT, 0), 257); /* a, h; not g */
    CHECK_EQ_I(jim_yaffs_entry(&fs, JIM_YAFFS_ROOT, 1), 260);
    CHECK_EQ_I(jim_yaffs_entry(&fs, JIM_YAFFS_ROOT, 2), 0);

    CHECK_EQ_I(jim_yaffs_read(&fs, f, 0, buf, sizeof buf), 4500);
    int ok = 1;
    for (uint32_t i = 0; i < 4500u; i++) {
        const uint32_t chunk = i / 2048u, at = i % 2048u;
        const uint8_t fill = chunk == 0 ? 0x10 : chunk == 1 ? 0x22 : 0x30; /* chunk 2 the newer; chunk 3 block 132's */
        ok &= buf[i] == (uint8_t)(fill + at * 7u);
    }
    CHECK(ok);
    CHECK_EQ_I(fs.ecc_fixed, 1);
    CHECK_EQ_I(jim_yaffs_read(&fs, f, 4500, buf, 10), 0);
    CHECK_EQ_I(jim_yaffs_read(&fs, f, 4096, buf, 1000), 404);
    CHECK_EQ_I(jim_yaffs_read(&fs, 259, 0, buf, 10), -1); /* deleted */
    CHECK_EQ_I(jim_yaffs_read(&fs, 260, 55u * 2048u - 1u, buf, 1), 1); /* h's last byte, found by the summary */
    CHECK_EQ_I(buf[0], (uint8_t)(62u + 2047u * 7u));

    nand[0][3][10] ^= 0x01; /* f's chunk 1 now has two bad bits in its first 256 bytes */
    nand[0][3][20] ^= 0x01;
    CHECK_EQ_I(jim_yaffs_read(&fs, f, 0, buf, 100), -1);
}

/* ---- the writer ---- */

static int ops_left; /* a power cut: the flash stops after this many operations (-1: never) */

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
    if (block < JIM_YAFFS_FIRST_BLOCK || block >= JIM_YAFFS_FIRST_BLOCK + HELD || page >= PAGES || ops_left == 0) {
        return -1;
    }
    ops_left -= ops_left > 0;
    uint8_t *p = nand[block - JIM_YAFFS_FIRST_BLOCK][page];
    for (uint32_t i = 0; i < PAGE + SPARE; i++) {
        if (p[i] != 0xFFu) {
            return -1; /* programming a page twice: a writer bug */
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

static void erase_all(void)
{
    for (uint32_t b = 0; b < HELD; b++) {
        for (uint32_t p = 0; p < PAGES; p++) {
            for (uint32_t i = 0; i < PAGE + SPARE; i++) {
                nand[b][p][i] = 0xFFu;
            }
        }
    }
}

static uint8_t big[70u * 2048u + 100u];

static int same_file(jim_yaffs *fs, const char *path, const uint8_t *want, uint32_t n)
{
    const uint32_t id = jim_yaffs_lookup(fs, path);
    const jim_yaffs_object *o = jim_yaffs_object_of(fs, id);
    if (!o || o->size != n) {
        return 0;
    }
    static uint8_t back[sizeof big];
    if (jim_yaffs_read(fs, id, 0, back, n) != (int32_t)n) {
        return 0;
    }
    int same = 1;
    for (uint32_t i = 0; i < n; i++) {
        same &= back[i] == want[i];
    }
    return same;
}

static void test_tags_ecc(void)
{
    /* two tags and their ECC as TE's code wrote them on a unit (E121) */
    static const uint8_t tags1[16] = { 0x89, 0xe0, 0x06, 0, 0x01, 0, 0, 0x30, 0, 0, 0, 0x80, 0, 0, 0, 0 };
    static const uint8_t ecc1[12] = { 0x33, 0xff, 0xff, 0xff, 0x0e, 0, 0, 0, 0x0e, 0, 0, 0 };
    static const uint8_t tags2[16] = { 0x3d, 0x62, 0x06, 0, 0x19, 0x02, 0, 0, 0x9d, 0x99, 0x01, 0, 0, 0x08, 0, 0 };
    static const uint8_t ecc2[12] = { 0x29, 0xff, 0xff, 0xff, 0x0f, 0, 0, 0, 0xf0, 0xff, 0xff, 0xff };
    uint8_t out[12];
    jim_yaffs_tags_ecc(tags1, out);
    for (unsigned i = 0; i < 12u; i++) {
        CHECK_EQ_I(out[i], ecc1[i]);
    }
    jim_yaffs_tags_ecc(tags2, out);
    for (unsigned i = 0; i < 12u; i++) {
        CHECK_EQ_I(out[i], ecc2[i]);
    }
}

static void test_write(void)
{
    erase_all();
    for (uint32_t i = 0; i < sizeof big; i++) {
        big[i] = (uint8_t)(i * 13u + (i >> 11));
    }
    /* TE's filesystem: the root, a checkpoint in block 133 */
    header(132, 0, 500, 1, JIM_YAFFS_DIR, 1, "", 0);
    header(132, 1, 500, 300, JIM_YAFFS_FILE, 1, "te.txt", 3);
    data(132, 2, 500, 300, 1, 3, 0x41);
    data(133, 0, 0x21, 0, 0, 0, 0);
    jim_yaffs fs;
    CHECK_EQ_I(jim_yaffs_mount(&fs, read_page, 0, memory, sizeof memory), 0);
    CHECK_EQ_I(fs.blocks_checkpoint, 1);
    CHECK_EQ_I(fs.max_sequence, 500);
    ops_left = -1;
    jim_yaffs_writer w;
    jim_yaffs_writer_init(&w, &fs, (jim_yaffs_flash){ flash_erase, flash_program, 0 });
    const uint32_t dir = jim_yaffs_mkdir(&w, "/", "jimos");
    CHECK(dir > 300u);
    CHECK_EQ_I(jim_yaffs_mkdir(&w, "/", "jimos"), 0);       /* taken */
    CHECK_EQ_I(jim_yaffs_mkdir(&w, "/nowhere", "x"), 0);    /* no such directory */
    CHECK_EQ_I(jim_yaffs_create(&w, "/jimos", "a/b", "x", 1), 0); /* a bad name */
    CHECK(jim_yaffs_create(&w, "/jimos", "big.bin", big, sizeof big) != 0); /* 71 chunks: past a block */
    CHECK(jim_yaffs_create(&w, "/jimos", "small", "hello", 5) != 0);
    CHECK(jim_yaffs_create(&w, "/jimos", "gone", "x", 1) != 0);
    CHECK_EQ_I(jim_yaffs_remove(&w, "/jimos/gone"), 0);
    CHECK_EQ_I(jim_yaffs_remove(&w, "/jimos"), -1); /* not empty */
    CHECK_EQ_I(jim_yaffs_remove(&w, "/"), -1);
    CHECK(same_file(&fs, "/jimos/big.bin", big, sizeof big)); /* the index kept up as it wrote */
    CHECK_EQ_I(jim_yaffs_lookup(&fs, "/jimos/gone"), 0);
    /* the checkpoint's block erased first; the writing went to free blocks: 133 (once the checkpoint's), 134 */
    CHECK_EQ_I(nand[1][0][PAGE + 4] == 0x21, 0);
    CHECK_EQ_I(nand[0][3][PAGE + 4], 0xFF); /* TE's block 132 left as it was */

    /* mounted again from the flash: everything as written, the full block found by its summary */
    CHECK_EQ_I(jim_yaffs_mount(&fs, read_page, 0, memory, sizeof memory), 0);
    CHECK_EQ_I(fs.blocks_checkpoint, 0);
    CHECK(fs.summaries >= 1u);
    CHECK(same_file(&fs, "/jimos/big.bin", big, sizeof big));
    CHECK(same_file(&fs, "/jimos/small", (const uint8_t *)"hello", 5));
    CHECK(same_file(&fs, "/te.txt", (const uint8_t *)"\x41\x48\x4f", 3));
    CHECK_EQ_I(jim_yaffs_lookup(&fs, "/jimos/gone"), 0);
    CHECK_EQ_I(fs.ecc_failed, 0);
}

/* A power cut after every flash operation of a file's writing: the filesystem always mounts; the file is absent,
 * empty or whole; what was there before is untouched. */
static void test_power_cut(void)
{
    static const uint32_t sizes[] = { 5, 63u * 2048u + 7u };
    for (unsigned s = 0; s < 2u; s++) {
        const uint32_t n = sizes[s];
        int completed = 0;
        for (int cut = 0; cut < 80 && !completed; cut++) {
            erase_all();
            header(132, 0, 500, 1, JIM_YAFFS_DIR, 1, "", 0);
            header(132, 1, 500, 300, JIM_YAFFS_FILE, 1, "te.txt", 3);
            data(132, 2, 500, 300, 1, 3, 0x41);
            jim_yaffs fs;
            CHECK_EQ_I(jim_yaffs_mount(&fs, read_page, 0, memory, sizeof memory), 0);
            jim_yaffs_writer w;
            jim_yaffs_writer_init(&w, &fs, (jim_yaffs_flash){ flash_erase, flash_program, 0 });
            ops_left = cut;
            const uint32_t id = jim_yaffs_create(&w, "/", "f", big, n);
            ops_left = -1;
            CHECK_EQ_I(jim_yaffs_mount(&fs, read_page, 0, memory, sizeof memory), 0);
            CHECK(same_file(&fs, "/te.txt", (const uint8_t *)"\x41\x48\x4f", 3));
            const uint32_t f = jim_yaffs_lookup(&fs, "/f");
            const jim_yaffs_object *o = jim_yaffs_object_of(&fs, f);
            if (id) {
                CHECK(same_file(&fs, "/f", big, n));
            } else {
                CHECK(!o || o->size == 0u); /* absent or empty, never part */
            }
            CHECK_EQ_I(fs.ecc_failed, 0);
            completed = id != 0; /* the cut came after the end */
        }
        CHECK(completed);
    }
}

static jim_yaffs_writer collect_w;

static void collect_all(jim_yaffs *fs, int *erased)
{
    jim_yaffs_writer_init(&collect_w, fs, (jim_yaffs_flash){ flash_erase, flash_program, 0 });
    for (uint32_t i = 0; i < 2u * (JIM_YAFFS_BLOCKS - JIM_YAFFS_FIRST_BLOCK); i++) {
        const int r = jim_yaffs_collect(&collect_w);
        CHECK(r >= 0);
        *erased += r > 0;
    }
}

static int block_erased(uint32_t block)
{
    for (uint32_t p = 0; p < PAGES; p++) {
        for (uint32_t i = 0; i < PAGE + SPARE; i++) {
            if (nand[block - JIM_YAFFS_FIRST_BLOCK][p][i] != 0xFFu) {
                return 0;
            }
        }
    }
    return 1;
}

/* JimOS's garbage collection: dead blocks of its own erased, in an order that never brings a removed file back;
 * a block with anything live kept; TE's blocks never touched. */
static void test_collect(void)
{
    erase_all();
    header(132, 0, 500, 1, JIM_YAFFS_DIR, 1, "", 0);
    header(132, 1, 500, 300, JIM_YAFFS_FILE, 1, "te.txt", 3);
    data(132, 2, 500, 300, 1, 3, 0x41);
    static uint8_t te_block[PAGES][PAGE + SPARE];
    for (uint32_t p = 0; p < PAGES; p++) {
        for (uint32_t i = 0; i < PAGE + SPARE; i++) {
            te_block[p][i] = nand[0][p][i];
        }
    }
    static jim_yaffs fs;
    CHECK_EQ_I(jim_yaffs_mount(&fs, read_page, 0, memory, sizeof memory), 0);
    ops_left = -1;
    static jim_yaffs_writer w;
    jim_yaffs_writer_init(&w, &fs, (jim_yaffs_flash){ flash_erase, flash_program, 0 });
    CHECK(jim_yaffs_create(&w, "/", "x", big, 70u * 2048u) != 0); /* session 1: blocks 133, 134 */
    jim_yaffs_writer_init(&w, &fs, (jim_yaffs_flash){ flash_erase, flash_program, 0 });
    CHECK(jim_yaffs_create(&w, "/", "y", "yyy", 3) != 0);        /* session 2: block 135, with x's removal */
    CHECK_EQ_I(jim_yaffs_remove(&w, "/x"), 0);
    int erased = 0;
    collect_all(&fs, &erased);
    CHECK_EQ_I(erased, 2); /* x's two blocks; 135 holds y */
    CHECK(block_erased(133) && block_erased(134) && !block_erased(135));
    CHECK(same_file(&fs, "/y", (const uint8_t *)"yyy", 3));
    jim_yaffs_writer_init(&w, &fs, (jim_yaffs_flash){ flash_erase, flash_program, 0 });
    CHECK_EQ_I(jim_yaffs_remove(&w, "/y"), 0); /* session 3: y's removal in a new block */
    const uint32_t removal_block = w.block;
    erased = 0;
    collect_all(&fs, &erased);
    CHECK_EQ_I(erased, 2); /* 135 (y's data, x's removal no longer needed), then the block of y's removal */
    CHECK(block_erased(135) && block_erased(removal_block));
    int te_same = 1;
    for (uint32_t p = 0; p < PAGES; p++) {
        for (uint32_t i = 0; i < PAGE + SPARE; i++) {
            te_same &= nand[0][p][i] == te_block[p][i];
        }
    }
    CHECK(te_same);
    CHECK_EQ_I(jim_yaffs_mount(&fs, read_page, 0, memory, sizeof memory), 0); /* nothing comes back */
    CHECK_EQ_I(jim_yaffs_lookup(&fs, "/x"), 0);
    CHECK_EQ_I(jim_yaffs_lookup(&fs, "/y"), 0);
    CHECK(same_file(&fs, "/te.txt", (const uint8_t *)"\x41\x48\x4f", 3));

    /* a block with a removed file and a live one is kept */
    jim_yaffs_writer_init(&w, &fs, (jim_yaffs_flash){ flash_erase, flash_program, 0 });
    CHECK(jim_yaffs_create(&w, "/", "p", "ppp", 3) != 0);
    CHECK(jim_yaffs_create(&w, "/", "q", "qqqq", 4) != 0);
    CHECK_EQ_I(jim_yaffs_remove(&w, "/p"), 0);
    erased = 0;
    collect_all(&fs, &erased);
    CHECK_EQ_I(erased, 0);
    CHECK_EQ_I(jim_yaffs_mount(&fs, read_page, 0, memory, sizeof memory), 0);
    CHECK(same_file(&fs, "/q", (const uint8_t *)"qqqq", 4));
    CHECK_EQ_I(jim_yaffs_lookup(&fs, "/p"), 0);
}

int main(void)
{
    RUN(test_hamming);
    RUN(test_filesystem);
    RUN(test_tags_ecc);
    RUN(test_write);
    RUN(test_power_cut);
    RUN(test_collect);
    return test_summary();
}
