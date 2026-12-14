/* JimOS's filesystem on the NAND (platform/op1/src/yaffs_fs.c, yaffs_format.c; ADR 0011), over a NAND in memory that
 * enforces the chip's and SAFETY.md S3's rules (support/nand_ram.c: every breach counted). Host only.
 *   the format: the NFC's Hamming code and the tags' ECC (single bits corrected, the unit's own tags reproduced);
 *   a mount over a filesystem as TE's code leaves one: newest copy wins, a removed file, a checkpoint and a bad
 *     block, summaries and their gaps, a header without extra information, data newer than its header;
 *   writing: files whole, rewrites, removal, directories, read-your-writes, listing, a remount reading it all back;
 *   power cuts at every flash operation of a rewrite and of a new file, then remounts: old or new, never part;
 *   garbage collection; the reserve; worn blocks (a failing program and erase) marked bad, nothing lost;
 *   refusals: TE-BOOT's files, bad names; a stream (a file written while it grows); a file handed over in parts. */
#include <string.h>

#include "support/nand_ram.h"
#include "support/test.h"
#include "yaffs_fs.h"

#define HELD 72u
#define LAST (JIM_YAFFS_FIRST_BLOCK + HELD - 1u)

static uint8_t nand_mem[HELD * 64u * NAND_RAM_PAGE];
static uint8_t index_mem[1536u << 10];
static uint8_t queue_mem[3u << 20];
static uint8_t big[600000], back[600000];
static nand_ram nand;
static jim_fs fs;

static uint32_t free_low; /* the fewest free blocks seen while ticking */
static uint32_t space_checks, space_wrong;

/* E308: the free space with its kept count of dead pages is what counting every block now gives. */
static void space_check(void)
{
    if (fs.state != JIM_FS_READY) {
        return;
    }
    uint32_t total, free_bytes, bad, reserve;
    jim_fs_space(&fs, &total, &free_bytes, &bad, &reserve);
    jim_fs_stats s;
    jim_fs_stats_of(&fs, &s);
    space_checks++;
    space_wrong += free_bytes != (s.blocks_free + s.blocks_checkpoint) * 64u * 2048u + s.dead_pages * 2048u;
}

static int mount(void)
{
    if (jim_fs_begin(&fs, nand_ram_flash(&nand), index_mem, sizeof index_mem, queue_mem, sizeof queue_mem)) {
        return -1;
    }
    for (int i = 0; i < 1000000 && fs.state == JIM_FS_MOUNTING; i++) {
        jim_fs_tick(&fs);
    }
    space_check();
    return fs.state == JIM_FS_READY ? 0 : -1;
}

/* Ticks until idle (or the power is cut): the work it took. */
static uint32_t flush(void)
{
    uint32_t n = 0;
    for (; n < 2000000u && !nand.cut && !jim_fs_idle(&fs); n++) {
        jim_fs_tick(&fs);
        space_check();
        if (fs.stats.blocks_free < free_low) {
            free_low = fs.stats.blocks_free;
        }
    }
    for (uint32_t k = 0; k < 2000u && !nand.cut && jim_fs_tick(&fs) > 0; k++) { /* the background's collecting */
        n++;
        space_check();
    }
    return n;
}

static int same_file(const char *path, const uint8_t *want, uint32_t n)
{
    if (jim_fs_read(&fs, path, 0, back, sizeof back) != (int32_t)n) {
        return 0;
    }
    return memcmp(back, want, n) == 0;
}

static void pattern(uint8_t *p, uint32_t n, uint32_t seed)
{
    for (uint32_t i = 0; i < n; i++) {
        p[i] = (uint8_t)(i * 13u + (i >> 11) + seed * 77u);
    }
}

static void test_hamming(void)
{
    uint8_t d[256], c[256];
    pattern(d, sizeof d, 1);
    uint16_t e0, e1;
    jim_yaffs_hamming(d, &e0, &e1);
    CHECK_EQ_I(jim_yaffs_correct(d, e0, e1), 0);
    for (unsigned bit = 0; bit < 2048u; bit++) { /* every single data bit corrected */
        memcpy(c, d, sizeof c);
        c[bit >> 3] ^= (uint8_t)(1u << (bit & 7u));
        CHECK_EQ_I(jim_yaffs_correct(c, e0, e1), 1);
        CHECK(memcmp(c, d, sizeof c) == 0);
    }
    for (unsigned bit = 0; bit < 22u; bit++) { /* a bit of the ECC itself: the data stands */
        memcpy(c, d, sizeof c);
        const uint16_t f0 = bit < 11u ? (uint16_t)(e0 ^ 1u << bit) : e0, f1 = bit < 11u ? e1 : (uint16_t)(e1 ^ 1u << (bit - 11u));
        CHECK_EQ_I(jim_yaffs_correct(c, f0, f1), 1);
        CHECK(memcmp(c, d, sizeof c) == 0);
    }
    c[3] ^= 1u;
    c[200] ^= 4u;
    CHECK_EQ_I(jim_yaffs_correct(c, e0, e1), -1); /* two: refused */
}

static void test_tags_ecc(void)
{
    /* two tags and their ECC as TE's code wrote them on a unit (E121) */
    static const uint8_t tags1[16] = { 0x89, 0xe0, 0x06, 0, 0x01, 0, 0, 0x30, 0, 0, 0, 0x80, 0, 0, 0, 0 };
    static const uint8_t ecc1[12] = { 0x33, 0xff, 0xff, 0xff, 0x0e, 0, 0, 0, 0x0e, 0, 0, 0 };
    static const uint8_t tags2[16] = { 0x3d, 0x62, 0x06, 0, 0x19, 0x02, 0, 0, 0x9d, 0x99, 0x01, 0, 0, 0x08, 0, 0 };
    static const uint8_t ecc2[12] = { 0x29, 0xff, 0xff, 0xff, 0x0f, 0, 0, 0, 0xf0, 0xff, 0xff, 0xff };
    uint8_t out[12], t[16];
    jim_yaffs_tags_ecc(tags1, out);
    CHECK(memcmp(out, ecc1, 12) == 0);
    jim_yaffs_tags_ecc(tags2, out);
    CHECK(memcmp(out, ecc2, 12) == 0);
    for (unsigned bit = 0; bit < 128u; bit++) { /* every single tag bit corrected */
        memcpy(t, tags2, 16);
        t[bit >> 3] ^= (uint8_t)(1u << (bit & 7u));
        CHECK_EQ_I(jim_yaffs_tags_correct(t, ecc2), 1);
        CHECK(memcmp(t, tags2, 16) == 0);
    }
    for (unsigned i = 0; i < 12u; i++) { /* one bit of the ECC: the tags stand */
        if (i >= 1u && i <= 3u) {
            continue; /* the three 0xFF bytes aren't checked */
        }
        uint8_t e[12];
        memcpy(e, ecc2, 12);
        e[i] ^= 1u;
        memcpy(t, tags2, 16);
        CHECK_EQ_I(jim_yaffs_tags_correct(t, e), 1);
        CHECK(memcmp(t, tags2, 16) == 0);
    }
    memcpy(t, tags2, 16);
    t[0] ^= 1u;
    t[9] ^= 2u;
    CHECK_EQ_I(jim_yaffs_tags_correct(t, ecc2), -1);
}

/* A filesystem as TE's code leaves one (E119-E121), blocks 132-139: */
static void te_filesystem(void)
{
    nand_ram_init(&nand, nand_mem, HELD);
    static uint8_t d[JIM_YAFFS_PAGE];
    /* block 132 (seq 500): /content (dir 300), /OP1_vdk.ldr (301, 3000 bytes), /content/a.raw (302, 10 bytes) */
    nand_ram_header(&nand, 132, 0, 500, 300, JIM_YAFFS_DIR, 1, "content", 0);
    pattern(d, sizeof d, 1);
    nand_ram_put(&nand, 132, 1, 500, 301, 1, 2048, d);
    pattern(d, sizeof d, 2);
    nand_ram_put(&nand, 132, 2, 500, 301, 2, 952, d);
    nand_ram_header(&nand, 132, 3, 500, 301, JIM_YAFFS_FILE, 1, "OP1_vdk.ldr", 3000);
    memset(d, 'a', sizeof d);
    nand_ram_put(&nand, 132, 4, 500, 302, 1, 10, d);
    nand_ram_header(&nand, 132, 5, 500, 302, JIM_YAFFS_FILE, 300, "a.raw", 10);
    /* an old copy of a.raw's chunk, older block 135 (seq 400): loses to block 132's */
    memset(d, 'X', sizeof d);
    nand_ram_put(&nand, 135, 0, 400, 302, 1, 10, d);
    /* block 133 (seq 501): /gone (303) written then removed as TE removes; /samsung.dat (304) */
    nand_ram_header(&nand, 133, 0, 501, 303, JIM_YAFFS_FILE, 1, "gone", 0);
    nand_ram_put(&nand, 133, 1, 501, 303, 1, 5, d);
    nand_ram_header(&nand, 133, 2, 501, 303, JIM_YAFFS_FILE, 1, "gone", 5);
    nand_ram_header(&nand, 133, 3, 501, 303, JIM_YAFFS_FILE, JIM_YAFFS_DELETED, "deleted", 0);
    memset(d, 's', sizeof d);
    nand_ram_put(&nand, 133, 4, 501, 304, 1, 4, d);
    nand_ram_header(&nand, 133, 5, 501, 304, JIM_YAFFS_FILE, 1, "samsung.dat", 4);
    /* block 134: TE-BOOT's checkpoint; block 136: retired */
    nand_ram_put(&nand, 134, 0, JIM_YAFFS_CHECKPOINT_SEQUENCE, 0x20, 1, 2048, 0);
    nand_ram_put(&nand, 136, 0, 499, 0x400, 1, 2048, 0);
    nand_ram_page(&nand, 136, 0)[JIM_YAFFS_PAGE] = 0;
    /* block 137 (seq 502), full, with a summary whose entry for page 2 is a gap (E120): /big (305), 62 chunks */
    uint8_t summary[JIM_YAFFS_PAGE];
    memset(summary, 0xFF, sizeof summary);
    for (uint32_t p = 0; p < 63u; p++) {
        uint32_t obj = 305, chunk = p, bytes = 2048;
        if (p == 62u) {
            nand_ram_header(&nand, 137, p, 502, 305, JIM_YAFFS_FILE, 1, "big", 60u * 2048u + 100u);
            obj = JIM_YAFFS_FILE << 28 | 305u;
            chunk = JIM_YAFFS_HEADER_FLAG | 1u;
            bytes = 60u * 2048u + 100u;
        } else if (p == 0u) {
            nand_ram_header(&nand, 137, 0, 502, 305, JIM_YAFFS_FILE, 1, "big", 0);
            obj = JIM_YAFFS_FILE << 28 | 305u;
            chunk = JIM_YAFFS_HEADER_FLAG | 1u;
            bytes = 0;
        } else {
            pattern(d, sizeof d, 100u + p);
            nand_ram_put(&nand, 137, p, 502, 305, p, p == 61u ? 100u : 2048u, d);
        }
        uint8_t *e = summary + 12u * p;
        jim_yaffs_put32(e, p == 2u ? 0u : obj);
        jim_yaffs_put32(e + 4, p == 2u ? 0u : chunk);
        jim_yaffs_put32(e + 8, p == 2u ? 0u : bytes);
    }
    nand_ram_put(&nand, 137, 63, 502, JIM_YAFFS_SUMMARY_OBJECT, 1, JIM_YAFFS_SUMMARY_BYTES, summary);
    /* block 138 (seq 503): a header without extra information (mkyaffs2's): /plain (306), 7 bytes */
    memset(d, 'p', sizeof d);
    nand_ram_put(&nand, 138, 0, 503, 306, 1, 7, d);
    static uint8_t h[JIM_YAFFS_PAGE];
    jim_yaffs_header(h, JIM_YAFFS_FILE, 1, "plain", 7, 0);
    nand_ram_put(&nand, 138, 1, 503, 306, 0, 0, h);
}

static void check_mount(int core_only)
{
    te_filesystem();
    nand.core_only = core_only;
    CHECK_EQ_I(mount(), 0);
    CHECK_EQ_I(fs.stats.blocks_checkpoint, 1);
    CHECK_EQ_I(fs.stats.summaries, 1);
    CHECK_EQ_I(fs.stats.summary_gaps, 1);
    CHECK_EQ_I(fs.max_sequence, 503);
    char name[64];
    uint32_t bytes;
    int dir;
    static const char *const root[] = { "OP1_vdk.ldr", "big", "content", "plain", "samsung.dat" };
    for (uint32_t i = 0; i < 5u; i++) {
        CHECK_EQ_I(jim_fs_list(&fs, "", i, name, sizeof name, &bytes, &dir), 0);
        CHECK(strcmp(name, root[i]) == 0);
        CHECK_EQ_I(dir, i == 2u);
    }
    CHECK_EQ_I(jim_fs_list(&fs, "", 5, name, sizeof name, &bytes, &dir), -1);
    CHECK_EQ_I(jim_fs_read(&fs, "content/a.raw", 0, back, 100), 10);
    CHECK(back[0] == 'a' && back[9] == 'a'); /* the newer copy */
    CHECK_EQ_I(jim_fs_read(&fs, "/plain", 0, back, 100), 7);
    CHECK(back[0] == 'p');
    CHECK_EQ_I(jim_fs_read(&fs, "gone", 0, back, 100), -1);
    static uint8_t want[3000];
    pattern(want, 2048, 1);
    pattern(back, 2048, 2);
    memcpy(want + 2048, back, 952);
    CHECK(same_file("OP1_vdk.ldr", want, 3000));
    CHECK_EQ_I(jim_fs_read(&fs, "big", 0, back, sizeof back), 60 * 2048 + 100);
    uint8_t d[2048];
    int ok = 1;
    for (uint32_t c = 1; c <= 61u; c++) {
        pattern(d, sizeof d, 100u + c);
        ok &= memcmp(back + (c - 1u) * 2048u, d, c == 61u ? 100u : 2048u) == 0;
    }
    CHECK(ok);
    CHECK_EQ_I(nand.violations, 0);
    CHECK_EQ_I(nand.programs + nand.erases, 0); /* a mount writes nothing */
    CHECK(core_only ? nand.part_reads == 0 : nand.part_reads > 0);
}

/* E136: the same with whole parts read with their ECC (the unit's page mode) and by plain reads, the ECC computed by
 * the filesystem (the core's path); a bit flipped on the chip corrected either way, two refused. */
static void test_mount(void)
{
    check_mount(0);
    check_mount(1);
    for (int core_only = 0; core_only < 2; core_only++) {
        te_filesystem();
        nand.core_only = core_only;
        nand_ram_page(&nand, 137, 5)[700] ^= 0x10u; /* big's chunk 5, its third part */
        nand_ram_page(&nand, 137, 63)[300] ^= 0x01u; /* the summary's second part */
        CHECK_EQ_I(mount(), 0);
        CHECK_EQ_I(fs.stats.summaries, 1);
        CHECK_EQ_I(jim_fs_read(&fs, "big", 0, back, sizeof back), 60 * 2048 + 100);
        uint8_t d[2048];
        pattern(d, sizeof d, 105u);
        CHECK(memcmp(back + 4u * 2048u, d, sizeof d) == 0);
        CHECK(fs.stats.ecc_fixed >= 2u);
        CHECK_EQ_I(fs.stats.ecc_failed, 0);
        nand_ram_page(&nand, 137, 7)[10] ^= 0x01u;
        nand_ram_page(&nand, 137, 7)[20] ^= 0x01u; /* two bits in one part: refused, never wrong data */
        fs.cache_addr = 0;
        CHECK_EQ_I(jim_fs_read(&fs, "big", 6u * 2048u, back, 2048), -1);
        CHECK_EQ_I(jim_fs_read(&fs, "big", 6u * 2048u + 512u, back, 1024), 1024); /* parts 2-5: clean */
        pattern(d, sizeof d, 107u);
        CHECK(memcmp(back, d + 512, 1024) == 0);
        CHECK_EQ_I(nand.violations, 0);
    }
}

static void test_write(void)
{
    te_filesystem();
    const uint32_t teboot = nand_ram_hash(&nand, 132, 133);
    CHECK_EQ_I(mount(), 0);
    pattern(big, 300000, 3);
    CHECK_EQ_I(jim_fs_write(&fs, "samples/kick.wav", big, 44, big + 44, 300000 - 44), 0);
    CHECK_EQ_I(jim_fs_write(&fs, "sounds/synth/x/a.jsnd", "hello", 5, 0, 0), 0);
    CHECK(same_file("samples/kick.wav", big, 300000)); /* read-your-writes: still queued */
    CHECK_EQ_I(nand.programs, 0);
    char name[32];
    int dir;
    CHECK_EQ_I(jim_fs_list(&fs, "", 3, name, sizeof name, 0, &dir), 0);
    CHECK(strcmp(name, "plain") == 0);
    CHECK_EQ_I(jim_fs_list(&fs, "", 4, name, sizeof name, 0, &dir), 0);
    CHECK(strcmp(name, "samples") == 0 && dir);
    flush();
    CHECK(fs.stats.blocks_checkpoint == 0); /* TE-BOOT's checkpoint dropped before the first write */
    CHECK(same_file("samples/kick.wav", big, 300000));
    CHECK(same_file("sounds/synth/x/a.jsnd", (const uint8_t *)"hello", 5));
    /* a rewrite, a removal, a rename over: then a remount sees it all */
    CHECK_EQ_I(jim_fs_write(&fs, "sounds/synth/x/a.jsnd", "bye", 3, 0, 0), 0);
    CHECK(same_file("sounds/synth/x/a.jsnd", (const uint8_t *)"bye", 3));
    CHECK_EQ_I(jim_fs_remove(&fs, "content/a.raw"), 0);
    CHECK_EQ_I(jim_fs_read(&fs, "content/a.raw", 0, back, 1), -1);
    CHECK_EQ_I(jim_fs_remove(&fs, "content"), 0); /* now empty */
    CHECK_EQ_I(jim_fs_remove(&fs, "samples"), -1); /* not empty */
    flush();
    CHECK_EQ_I(nand_ram_hash(&nand, 132, 133), teboot); /* TE's blocks: only the pages it needs are moved, never these */
    CHECK_EQ_I(mount(), 0);
    CHECK(same_file("samples/kick.wav", big, 300000));
    CHECK(same_file("sounds/synth/x/a.jsnd", (const uint8_t *)"bye", 3));
    CHECK_EQ_I(jim_fs_read(&fs, "content/a.raw", 0, back, 1), -1);
    CHECK_EQ_I(jim_fs_read(&fs, "content", 0, back, 1), -1);
    CHECK_EQ_I(jim_fs_list(&fs, "sounds/synth/x", 1, name, sizeof name, 0, &dir), -1);
    CHECK_EQ_I(fs.op_count, 0); /* nothing to clean up */
    CHECK_EQ_I(nand.violations, 0);
}

static void test_refusals(void)
{
    te_filesystem();
    CHECK_EQ_I(mount(), 0);
    CHECK_EQ_I(jim_fs_protected("OP1_vdk.ldr"), 1);
    CHECK_EQ_I(jim_fs_protected("/samsung.dat"), 1);
    CHECK_EQ_I(jim_fs_protected("content/OP1_vdk.ldr"), 0);
    CHECK_EQ_I(jim_fs_write(&fs, "OP1_vdk.ldr", "x", 1, 0, 0), -1);
    CHECK_EQ_I(jim_fs_write(&fs, "/samsung.dat", "x", 1, 0, 0), -1);
    CHECK_EQ_I(jim_fs_remove(&fs, "OP1_vdk.ldr"), -1);
    CHECK_EQ_I(jim_fs_remove(&fs, "samsung.dat"), -1);
    CHECK_EQ_I(jim_fs_remove(&fs, ""), -1);
    CHECK_EQ_I(jim_fs_write(&fs, "a/../b", "x", 1, 0, 0), -1);
    CHECK_EQ_I(jim_fs_write(&fs, "a/.jimos.00123.tmp", "x", 1, 0, 0), -1);
    CHECK_EQ_I(jim_fs_write(&fs, "content", "x", 1, 0, 0), -1); /* a directory there */
    CHECK_EQ_I(jim_fs_write(&fs, "plain/x", "x", 1, 0, 0), -1); /* a file as a directory */
    CHECK_EQ_I(jim_fs_remove(&fs, "nothing"), -1);
    CHECK_EQ_I(fs.op_count, 0);
    /* collecting everything it can never moves TE-BOOT's files' pages, nor erases their blocks */
    CHECK_EQ_I(jim_fs_write(&fs, "x", "x", 1, 0, 0), 0);
    flush();
    const uint32_t before = nand_ram_hash(&nand, 133, 133);
    jim_fs_collect_all(&fs);
    CHECK_EQ_I(nand_ram_hash(&nand, 133, 133), before);
    CHECK_EQ_I(nand_ram_hash(&nand, 132, 132) != 0, 1);
    CHECK(nand_ram_page(&nand, 132, 3)[JIM_YAFFS_PAGE + 4] != 0xFF); /* /OP1_vdk.ldr's header where it was */
    CHECK_EQ_I(nand.violations, 0);
}

/* Power cuts at every flash operation of a rewrite of an existing file and of a new one; after each, a remount: the
 * file is the old or the new, whole; no temporary file is left once the cleanup has run; the rest intact. */
static void test_power_cut(void)
{
    static uint8_t base[HELD * 64u * NAND_RAM_PAGE];
    te_filesystem();
    CHECK_EQ_I(mount(), 0);
    pattern(big, 9000, 4);
    CHECK_EQ_I(jim_fs_write(&fs, "f/old.bin", big, 9000, 0, 0), 0);
    flush();
    memcpy(base, nand_mem, sizeof base);
    pattern(back, 7000, 5);
    static uint8_t newer[7000];
    memcpy(newer, back, sizeof newer);
    uint32_t ops = 0, olds = 0, news = 0;
    for (long cut = 0;; cut++) {
        memcpy(nand_mem, base, sizeof base);
        nand.cut = 0;
        nand.cut_after = -1;
        CHECK_EQ_I(mount(), 0);
        nand.cut_after = cut;
        CHECK_EQ_I(jim_fs_write(&fs, "f/old.bin", newer, sizeof newer, 0, 0), 0);
        CHECK_EQ_I(jim_fs_write(&fs, "f/new.bin", newer, 5000, 0, 0), 0);
        flush();
        const int whole = !nand.cut;
        nand.cut = 0;
        nand.cut_after = -1;
        CHECK_EQ_I(mount(), 0);
        if (same_file("f/old.bin", big, 9000)) {
            olds++;
        } else {
            CHECK(same_file("f/old.bin", newer, sizeof newer));
            news++;
        }
        const int32_t n = jim_fs_read(&fs, "f/new.bin", 0, back, sizeof back);
        CHECK(n == -1 || (n == 5000 && memcmp(back, newer, 5000) == 0));
        flush(); /* the cleanup */
        char name[32];
        uint32_t entries = 0;
        while (jim_fs_list(&fs, "f", entries, name, sizeof name, 0, 0) == 0) {
            CHECK(name[0] != '.');
            entries++;
        }
        CHECK(entries == 1u || entries == 2u);
        CHECK_EQ_I(mount(), 0);
        CHECK_EQ_I(fs.op_count, 0);
        CHECK_EQ_I(jim_fs_read(&fs, "plain", 0, back, 7), 7);
        CHECK_EQ_I(nand.violations, 0);
        ops++;
        if (whole) {
            break;
        }
    }
    CHECK(olds > 3u && news > 0u);
    test_print("    cuts: ");
    test_print_int(ops);
    test_print("\n");
}

/* Renames and moves (disk mode's commit, docs/further-reading/plans/disk-mode.md): a file, a directory with what is in it, a file over
 * another; refusals; all of it after a remount; then power cuts at every flash operation of a rename over a file: the
 * old pair or the new, never neither, nothing left over. And a directory made empty. */
static void test_rename(void)
{
    te_filesystem();
    CHECK_EQ_I(mount(), 0);
    pattern(big, 9000, 6);
    CHECK_EQ_I(jim_fs_write(&fs, "d/a.bin", big, 9000, 0, 0), 0);
    CHECK_EQ_I(jim_fs_write(&fs, "d/sub/b.bin", "bee", 3, 0, 0), 0);
    CHECK_EQ_I(jim_fs_write(&fs, "d/c.bin", "sea", 3, 0, 0), 0);
    CHECK_EQ_I(jim_fs_rename(&fs, "d/a.bin", "e/a2.bin"), -1); /* its write still queued */
    flush();
    CHECK_EQ_I(jim_fs_rename(&fs, "d/a.bin", "e/a2.bin"), 0); /* a move, its directory made */
    CHECK(same_file("e/a2.bin", big, 9000));
    CHECK_EQ_I(jim_fs_read(&fs, "d/a.bin", 0, back, 1), -1);
    CHECK_EQ_I(jim_fs_rename(&fs, "d/sub", "d/sub2"), 0); /* a directory, its files with it */
    CHECK(same_file("d/sub2/b.bin", (const uint8_t *)"bee", 3));
    CHECK_EQ_I(jim_fs_rename(&fs, "d", "d/sub2/x"), -1);     /* into itself */
    CHECK_EQ_I(jim_fs_rename(&fs, "d/c.bin", "d/sub2"), -1);  /* onto a directory */
    CHECK_EQ_I(jim_fs_rename(&fs, "OP1_vdk.ldr", "x.ldr"), -1);
    CHECK_EQ_I(jim_fs_rename(&fs, "d/c.bin", "samsung.dat"), -1);
    CHECK_EQ_I(jim_fs_rename(&fs, "nothing", "x"), -1);
    CHECK_EQ_I(jim_fs_mkdir(&fs, "empty/inner"), 0);
    CHECK_EQ_I(jim_fs_mkdir(&fs, "empty/inner"), 0);
    CHECK_EQ_I(jim_fs_mkdir(&fs, "d/c.bin"), -1);
    flush();
    CHECK_EQ_I(jim_fs_rename(&fs, "d/c.bin", "d/sub2/b.bin"), 0); /* over a file */
    CHECK(same_file("d/sub2/b.bin", (const uint8_t *)"sea", 3));
    CHECK_EQ_I(jim_fs_read(&fs, "d/c.bin", 0, back, 1), -1);
    flush();
    CHECK_EQ_I(mount(), 0);
    CHECK(same_file("e/a2.bin", big, 9000));
    CHECK(same_file("d/sub2/b.bin", (const uint8_t *)"sea", 3));
    CHECK_EQ_I(jim_fs_read(&fs, "d/a.bin", 0, back, 1), -1);
    CHECK_EQ_I(jim_fs_read(&fs, "d/c.bin", 0, back, 1), -1);
    char name[32];
    int dir = 0;
    CHECK_EQ_I(jim_fs_list(&fs, "empty", 0, name, sizeof name, 0, &dir), 0);
    CHECK(strcmp(name, "inner") == 0 && dir);
    CHECK_EQ_I(jim_fs_list(&fs, "d", 1, name, sizeof name, 0, &dir), -1); /* d holds sub2 only */
    CHECK_EQ_I(fs.op_count, 0);
    CHECK_EQ_I(nand.violations, 0);

    static uint8_t base[HELD * 64u * NAND_RAM_PAGE];
    CHECK_EQ_I(jim_fs_write(&fs, "r/one.bin", big, 5000, 0, 0), 0);
    CHECK_EQ_I(jim_fs_write(&fs, "r/two.bin", big + 100, 6000, 0, 0), 0);
    flush();
    memcpy(base, nand_mem, sizeof base);
    uint32_t cuts = 0, olds = 0, news = 0;
    for (long cut = 0;; cut++) {
        memcpy(nand_mem, base, sizeof base);
        nand.cut = 0;
        nand.cut_after = -1;
        CHECK_EQ_I(mount(), 0);
        nand.cut_after = cut;
        CHECK_EQ_I(jim_fs_rename(&fs, "r/one.bin", "r/two.bin"), 0);
        CHECK_EQ_I(jim_fs_rename(&fs, "d/sub2", "moved"), 0);
        flush();
        const int whole = !nand.cut;
        nand.cut = 0;
        nand.cut_after = -1;
        CHECK_EQ_I(mount(), 0);
        flush(); /* the cleanup */
        CHECK_EQ_I(mount(), 0);
        if (same_file("r/one.bin", big, 5000)) {
            CHECK(same_file("r/two.bin", big + 100, 6000));
            olds++;
        } else {
            CHECK(same_file("r/two.bin", big, 5000));
            CHECK_EQ_I(jim_fs_list(&fs, "r", 1, name, sizeof name, 0, 0), -1); /* one file left */
            news++;
        }
        const int at_old = same_file("d/sub2/b.bin", (const uint8_t *)"sea", 3);
        const int at_new = same_file("moved/b.bin", (const uint8_t *)"sea", 3);
        CHECK(at_old != at_new);
        CHECK_EQ_I(fs.op_count, 0);
        CHECK_EQ_I(nand.violations, 0);
        cuts++;
        if (whole) {
            break;
        }
    }
    CHECK(olds > 0u && news > 0u);
    test_print("    cuts: ");
    test_print_int(cuts);
    test_print("\n");
}

static void test_collect(void)
{
    nand_ram_init(&nand, nand_mem, HELD);
    CHECK_EQ_I(mount(), 0);
    const uint32_t start_free = fs.stats.blocks_free;
    free_low = start_free;
    /* write, rewrite, remove, many times over: far more than the NAND holds */
    for (uint32_t round = 0; round < 40u; round++) {
        for (uint32_t f = 0; f < 6u; f++) {
            char path[32] = "r/f0";
            path[3] = (char)('0' + f);
            pattern(big, 100000u + f * 1000u, round * 7u + f);
            CHECK_EQ_I(jim_fs_write(&fs, path, big, 100000u + f * 1000u, 0, 0), 0);
            flush();
        }
        if (round % 5u == 4u) {
            CHECK_EQ_I(jim_fs_remove(&fs, "r/f2"), 0);
            flush();
        }
    }
    CHECK(free_low >= JIM_YAFFS_RESERVE);
    CHECK(fs.stats.gc_erases > 100u);
    CHECK_EQ_I(mount(), 0);
    for (uint32_t f = 0; f < 6u; f++) {
        char path[32] = "r/f0";
        path[3] = (char)('0' + f);
        pattern(big, 100000u + f * 1000u, 39u * 7u + f);
        CHECK(f == 2u ? jim_fs_read(&fs, path, 0, back, 1) == -1 : same_file(path, big, 100000u + f * 1000u));
    }
    flush();
    CHECK(fs.stats.blocks_free > start_free - 8u); /* garbage collected back */
    CHECK_EQ_I(nand.violations, 0);
}

static void test_reserve(void)
{
    nand_ram_init(&nand, nand_mem, HELD);
    CHECK_EQ_I(mount(), 0);
    free_low = fs.stats.blocks_free;
    uint32_t files = 0;
    for (; files < 1000u; files++) {
        char path[32] = "full/000";
        path[5] = (char)('0' + files / 100u);
        path[6] = (char)('0' + files / 10u % 10u);
        path[7] = (char)('0' + files % 10u);
        if (jim_fs_write(&fs, path, big, 200000, 0, 0)) {
            break;
        }
        flush();
    }
    CHECK(files > 10u && files < 1000u);
    CHECK(free_low >= JIM_YAFFS_RESERVE);
    CHECK(fs.stats.blocks_free >= JIM_YAFFS_RESERVE);
    /* removing makes room again */
    CHECK_EQ_I(jim_fs_remove(&fs, "full/000"), 0);
    CHECK_EQ_I(jim_fs_remove(&fs, "full/001"), 0);
    flush();
    CHECK_EQ_I(jim_fs_write(&fs, "full/again", big, 200000, 0, 0), 0);
    flush();
    CHECK(fs.stats.blocks_free >= JIM_YAFFS_RESERVE);
    CHECK_EQ_I(mount(), 0);
    CHECK(same_file("full/again", big, 200000));
    CHECK_EQ_I(nand.violations, 0);
}

static void test_worn(void)
{
    nand_ram_init(&nand, nand_mem, HELD);
    CHECK_EQ_I(mount(), 0);
    pattern(big, 200000, 9);
    nand.fail_program = 30; /* mid-file: that block is retired, its pages moved out, then it is marked bad */
    CHECK_EQ_I(jim_fs_write(&fs, "w/a", big, 200000, 0, 0), 0);
    flush();
    jim_fs_collect_all(&fs);
    CHECK(same_file("w/a", big, 200000));
    CHECK_EQ_I(nand.marks, 1);
    nand.fail_erase = (long)nand.erases + 1; /* the next erase fails: that block too */
    for (uint32_t i = 0; i < 4u; i++) {
        CHECK_EQ_I(jim_fs_write(&fs, "w/b", big, 150000, 0, 0), 0);
        flush();
    }
    jim_fs_collect_all(&fs);
    CHECK_EQ_I(nand.marks, 2);
    CHECK_EQ_I(mount(), 0);
    CHECK_EQ_I(fs.stats.blocks_bad, 4096u - 132u - HELD + 2u);
    CHECK(same_file("w/a", big, 200000));
    CHECK(same_file("w/b", big, 150000));
    CHECK_EQ_I(nand.violations, 0);
}

static void test_stream(void)
{
    nand_ram_init(&nand, nand_mem, HELD);
    CHECK_EQ_I(mount(), 0);
    pattern(big, 300000, 11);
    CHECK_EQ_I(jim_fs_write(&fs, "album/rec.wav", "old!", 4, 0, 0), 0);
    flush();
    CHECK_EQ_I(jim_fs_stream_begin(&fs, "album/rec.wav", 44), 0);
    CHECK_EQ_I(jim_fs_stream_begin(&fs, "album/other.wav", 44), -1); /* one at a time */
    uint32_t sent = 44;
    while (sent < 300000u) {
        const uint32_t n = 300000u - sent < 1000u ? 300000u - sent : 1000u;
        const int32_t took = jim_fs_stream(&fs, big + sent, n);
        CHECK(took >= 0);
        sent += (uint32_t)took;
        jim_fs_tick(&fs);
    }
    CHECK(same_file("album/rec.wav", (const uint8_t *)"old!", 4)); /* the old one until the end */
    int r;
    for (int i = 0; i < 100000 && (r = jim_fs_stream_end(&fs, big)) == 1; i++) {
        jim_fs_tick(&fs);
    }
    CHECK_EQ_I(r, 0);
    CHECK(same_file("album/rec.wav", big, 300000));
    flush();
    CHECK_EQ_I(mount(), 0);
    CHECK(same_file("album/rec.wav", big, 300000));
    char name[32];
    CHECK_EQ_I(jim_fs_list(&fs, "album", 1, name, sizeof name, 0, 0), -1); /* the old one gone */
    /* an aborted stream: the old file stays */
    CHECK_EQ_I(jim_fs_stream_begin(&fs, "album/rec.wav", 0), 0);
    CHECK(jim_fs_stream(&fs, big, 9000) > 0);
    flush();
    jim_fs_stream_abort(&fs);
    flush();
    CHECK(same_file("album/rec.wav", big, 300000));
    CHECK_EQ_I(mount(), 0);
    CHECK(same_file("album/rec.wav", big, 300000));
    CHECK_EQ_I(fs.op_count, 0);
    CHECK_EQ_I(nand.violations, 0);
}

/* E306: a whole file handed over in parts (jim_fs_write_begin/_part): the chip holds exactly what one jim_fs_write
 * leaves, with a write asked between the parts written after it; abort leaves the old file; a newer file of its name
 * asked while its parts come is the one kept. */
static uint8_t snapshot[HELD * 64u * NAND_RAM_PAGE];

static uint32_t parts_run(int in_parts)
{
    memcpy(nand_mem, snapshot, sizeof snapshot);
    nand.programs = nand.erases = 0;
    CHECK_EQ_I(mount(), 0);
    pattern(big, 131328, 21);
    if (!in_parts) { /* the passes its parts take, then the whole in one call */
        for (int i = 0; i < 16; i++) {
            jim_fs_tick(&fs);
        }
        CHECK_EQ_I(jim_fs_write(&fs, "tape/00/0001", big, 131328, 0, 0), 0);
        CHECK_EQ_I(jim_fs_write(&fs, "tape/table", "after", 5, 0, 0), 0);
    } else {
        CHECK_EQ_I(jim_fs_write_begin(&fs, "tape/00/0001", 131328), 0);
        CHECK_EQ_I(jim_fs_write_begin(&fs, "tape/00/0002", 10), -1); /* one at a time */
        uint32_t sent = 0, programs = 0;
        while (sent < 131328u) {
            const uint32_t n = 131328u - sent < 8192u ? 131328u - sent : 8192u;
            CHECK(same_file("tape/00/0001", (const uint8_t *)"old", 3)); /* the old one until the last part */
            CHECK_EQ_I(jim_fs_write_part(&fs, big + sent, n), sent + n < 131328u ? 1 : 0);
            if (!sent) {
                CHECK_EQ_I(jim_fs_write(&fs, "tape/table", "after", 5, 0, 0), 0);
                CHECK_EQ_I(jim_fs_remove(&fs, "tape/00"), -1); /* not empty: the file is to go there */
            }
            sent += n;
            const uint32_t before = nand.programs, collected = fs.stats.gc_copies;
            jim_fs_tick(&fs);
            programs += nand.programs - before - (fs.stats.gc_copies - collected); /* (the collecting goes on meanwhile) */
            CHECK(sent >= 131328u || programs == 0); /* nothing of it, or after it */
        }
    }
    CHECK(same_file("tape/00/0001", big, 131328));
    flush();
    CHECK_EQ_I(mount(), 0);
    CHECK(same_file("tape/00/0001", big, 131328));
    CHECK(same_file("tape/table", (const uint8_t *)"after", 5));
    CHECK_EQ_I(nand.violations, 0);
    return nand_ram_hash(&nand, JIM_YAFFS_FIRST_BLOCK, LAST);
}

static void test_parts(void)
{
    nand_ram_init(&nand, nand_mem, HELD);
    CHECK_EQ_I(mount(), 0);
    CHECK_EQ_I(jim_fs_write(&fs, "tape/00/0001", "old", 3, 0, 0), 0);
    flush();
    memcpy(snapshot, nand_mem, sizeof snapshot);
    const uint32_t whole = parts_run(0), whole_programs = nand.programs;
    CHECK_EQ_I(parts_run(1), whole);
    CHECK_EQ_I(nand.programs, whole_programs);
    /* abort, and a part too many: nothing written, the old file stays */
    CHECK_EQ_I(jim_fs_write_begin(&fs, "tape/00/0001", 20000), 0);
    CHECK_EQ_I(jim_fs_write_part(&fs, big, 8192), 1);
    jim_fs_write_abort(&fs);
    flush();
    CHECK(same_file("tape/00/0001", big, 131328));
    CHECK_EQ_I(jim_fs_write_begin(&fs, "tape/00/0003", 100), 0);
    CHECK_EQ_I(jim_fs_write_part(&fs, big, 101), -1);
    CHECK_EQ_I(jim_fs_write_part(&fs, big, 100), -1); /* (dropped) */
    flush();
    CHECK_EQ_I(jim_fs_read(&fs, "tape/00/0003", 0, back, 1), -1);
    /* a newer file of the name asked while the parts come: it is the one kept */
    CHECK_EQ_I(jim_fs_write_begin(&fs, "tape/00/0001", 9000), 0);
    CHECK_EQ_I(jim_fs_write_part(&fs, back, 8192), 1);
    CHECK_EQ_I(jim_fs_write(&fs, "tape/00/0001", "newer", 5, 0, 0), 0);
    CHECK_EQ_I(jim_fs_write_part(&fs, back, 808), 0);
    CHECK(same_file("tape/00/0001", (const uint8_t *)"newer", 5));
    flush();
    CHECK_EQ_I(mount(), 0);
    CHECK(same_file("tape/00/0001", (const uint8_t *)"newer", 5));
    /* an empty file, whole at its begin */
    CHECK_EQ_I(jim_fs_write_begin(&fs, "tape/empty", 0), 0);
    CHECK_EQ_I(jim_fs_read(&fs, "tape/empty", 0, back, 1), 0);
    flush();
    CHECK_EQ_I(fs.op_count, 0);
    CHECK_EQ_I(nand.violations, 0);
}

int main(void)
{
    RUN(test_hamming);
    RUN(test_tags_ecc);
    RUN(test_mount);
    RUN(test_write);
    RUN(test_refusals);
    RUN(test_power_cut);
    RUN(test_rename);
    RUN(test_collect);
    RUN(test_reserve);
    RUN(test_worn);
    RUN(test_stream);
    RUN(test_parts);
    CHECK(space_checks > 10000u);
    CHECK_EQ_I(space_wrong, 0);
    return test_summary();
}
