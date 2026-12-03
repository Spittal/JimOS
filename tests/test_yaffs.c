/* The YAFFS2 reader (platform/op1/src/yaffs_read.c, M7): the NFC's Hamming code, and a small filesystem laid out in
 * the format read from a unit (E119): newest copy wins by sequence number then page, deleted and truncated files,
 * a retired block and a checkpoint ignored, summaries used, single-bit errors corrected, a double one refused. */
#include "support/test.h"
#include "yaffs_read.h"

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

int main(void)
{
    RUN(test_hamming);
    RUN(test_filesystem);
    return test_summary();
}
