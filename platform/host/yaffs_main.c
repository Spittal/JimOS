/*
 * jimos-yaffs: JimOS's filesystem (platform/op1/src/yaffs_fs.c, ADR 0011) over an op1emu NAND image, on this computer.
 * The image: every page's 2048 bytes of data, block after block, then every page's 64 spare bytes (op1emu's layout).
 *
 *   jimos-yaffs IMAGE stat            what the mount found
 *   jimos-yaffs IMAGE ls [PATH]       a directory's entries (default the root), with sizes
 *   jimos-yaffs IMAGE tree            every file's path and size, every directory's path
 *   jimos-yaffs IMAGE cat PATH        a file's bytes to stdout
 * Writing, the image changed in place (work on a copy), as the unit would: queued, then flushed page by page:
 *   jimos-yaffs IMAGE put PATH FILE   FILE's bytes as PATH (written whole, or streamed when big)
 *   jimos-yaffs IMAGE rm PATH         removes a file or an empty directory
 *   jimos-yaffs IMAGE gc              garbage collection: every block with a dead page collected
 * The image keeps the NAND's rules: a page programmed only when erased, nothing below block 132, a bad block never
 * erased or programmed. JIMOS_YAFFS_CUT=N stops the flash after N programs, erases and marks, as a power cut would
 * (the tool then fails).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "yaffs_fs.h"

#define PAGE JIM_YAFFS_PAGE
#define SPARE JIM_YAFFS_SPARE
#define PAGES JIM_YAFFS_PAGES

static FILE *image;
static long cut = -1;
static int was_cut, broke;

static int image_read(void *ctx, uint32_t block, uint32_t page, uint32_t column, uint8_t *out, uint32_t n)
{
    (void)ctx;
    const uint64_t index = (uint64_t)block * PAGES + page;
    if (block >= JIM_YAFFS_BLOCKS || page >= PAGES) {
        return -1;
    }
    while (n) {
        uint64_t at;
        uint32_t take;
        if (column < PAGE) {
            at = index * PAGE + column;
            take = PAGE - column < n ? PAGE - column : n;
        } else {
            at = (uint64_t)JIM_YAFFS_BLOCKS * PAGES * PAGE + index * SPARE + (column - PAGE);
            take = PAGE + SPARE - column < n ? PAGE + SPARE - column : n;
        }
        if (take == 0 || fseeko(image, (off_t)at, SEEK_SET) || fread(out, 1, take, image) != take) {
            return -1;
        }
        out += take;
        n -= take;
        column += take;
    }
    return 0;
}

static int write_at(uint64_t at, const uint8_t *p, uint32_t n)
{
    return fseeko(image, (off_t)at, SEEK_SET) || fwrite(p, 1, n, image) != n ? -1 : 0;
}

static int powered(void)
{
    if (cut == 0) {
        was_cut = 1;
        return 0;
    }
    cut -= cut > 0;
    return 1;
}

static int bad(uint32_t block)
{
    uint8_t s0, s1;
    return image_read(0, block, 0, PAGE, &s0, 1) || image_read(0, block, 1, PAGE, &s1, 1) || s0 != 0xFF || s1 != 0xFF;
}

static int image_erase(void *ctx, uint32_t block)
{
    (void)ctx;
    if (block < JIM_YAFFS_FIRST_BLOCK || block >= JIM_YAFFS_BLOCKS || bad(block)) {
        fprintf(stderr, "jimos-yaffs: an erase of block %u refused\n", block);
        broke = 1;
        return -1;
    }
    if (!powered()) {
        return -1;
    }
    static uint8_t ff[PAGE * PAGES];
    memset(ff, 0xFF, sizeof ff);
    const uint64_t index = (uint64_t)block * PAGES;
    return write_at(index * PAGE, ff, PAGE * PAGES) ||
           write_at((uint64_t)JIM_YAFFS_BLOCKS * PAGES * PAGE + index * SPARE, ff, SPARE * PAGES);
}

static int image_program(void *ctx, uint32_t block, uint32_t page, const uint8_t *data, const uint8_t *spare)
{
    uint8_t old[PAGE + SPARE];
    if (block < JIM_YAFFS_FIRST_BLOCK || block >= JIM_YAFFS_BLOCKS || bad(block) ||
        image_read(ctx, block, page, 0, old, PAGE + SPARE)) {
        fprintf(stderr, "jimos-yaffs: a program of block %u refused\n", block);
        broke = 1;
        return -1;
    }
    for (uint32_t i = 0; i < PAGE + SPARE; i++) {
        if (old[i] != 0xFFu) {
            fprintf(stderr, "jimos-yaffs: block %u page %u programmed twice\n", block, page);
            broke = 1;
            return -1;
        }
    }
    if (!powered()) {
        return -1;
    }
    const uint64_t index = (uint64_t)block * PAGES + page;
    return write_at(index * PAGE, data, PAGE) ||
           write_at((uint64_t)JIM_YAFFS_BLOCKS * PAGES * PAGE + index * SPARE, spare, SPARE);
}

static int image_mark_bad(void *ctx, uint32_t block)
{
    (void)ctx;
    if (block < JIM_YAFFS_FIRST_BLOCK || block >= JIM_YAFFS_BLOCKS) {
        broke = 1;
        return -1;
    }
    if (!powered()) {
        return -1;
    }
    const uint8_t zero = 0;
    for (uint32_t p = 0; p < 2u; p++) {
        if (write_at((uint64_t)JIM_YAFFS_BLOCKS * PAGES * PAGE + ((uint64_t)block * PAGES + p) * SPARE, &zero, 1)) {
            return -1;
        }
    }
    fprintf(stderr, "jimos-yaffs: block %u marked bad\n", block);
    return 0;
}

static jim_fs fs;

static int flush(void)
{
    for (long i = 0; i < 100000000L && !jim_fs_idle(&fs); i++) {
        if (jim_fs_tick(&fs) < 0 || was_cut) {
            return -1;
        }
    }
    return was_cut || broke ? -1 : 0;
}

static void tree(const char *dir)
{
    char name[256], path[2048];
    uint32_t bytes;
    int is_dir;
    for (uint32_t i = 0; jim_fs_list(&fs, dir, i, name, sizeof name, &bytes, &is_dir) == 0; i++) {
        snprintf(path, sizeof path, "%s%s%s", dir, dir[0] ? "/" : "", name);
        if (is_dir) {
            printf("/%s/\n", path);
            tree(path);
        } else {
            printf("/%s  %u\n", path, bytes);
        }
    }
}

static int put(const char *path, const char *file)
{
    FILE *in = fopen(file, "rb");
    static uint8_t data[96u << 20];
    const size_t n = in ? fread(data, 1, sizeof data, in) : 0;
    if (!in) {
        perror(file);
        return -1;
    }
    fclose(in);
    if (n <= (2u << 20)) {
        return jim_fs_write(&fs, path, data, (uint32_t)n, 0, 0) || flush();
    }
    if (jim_fs_stream_begin(&fs, path, 0)) {
        return -1;
    }
    for (size_t at = 0; at < n;) {
        const int32_t took = jim_fs_stream(&fs, data + at, (uint32_t)(n - at < 65536u ? n - at : 65536u));
        if (took < 0 || jim_fs_tick(&fs) < 0 || was_cut) {
            return -1;
        }
        at += (size_t)took;
    }
    int r;
    while ((r = jim_fs_stream_end(&fs, 0)) == 1) {
        if (jim_fs_tick(&fs) < 0 || was_cut) {
            return -1;
        }
    }
    return r || flush();
}

int main(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "usage: jimos-yaffs IMAGE stat | ls [PATH] | tree | cat PATH | put PATH FILE | rm PATH | mv FROM TO | mkdir PATH | gc\n");
        return 2;
    }
    const char *verb = argv[2];
    const int writing = !strcmp(verb, "put") || !strcmp(verb, "rm") || !strcmp(verb, "gc") || !strcmp(verb, "mv") ||
                        !strcmp(verb, "mkdir");
    image = fopen(argv[1], writing ? "r+b" : "rb");
    if (!image) {
        perror(argv[1]);
        return 1;
    }
    cut = writing && getenv("JIMOS_YAFFS_CUT") ? atol(getenv("JIMOS_YAFFS_CUT")) : -1;
    static uint8_t index[1536u << 10], queue[3u << 20];
    const jim_fs_flash flash = { image_read, image_erase, image_program, image_mark_bad, 0, 0 }; /* the ECC computed here */
    if (jim_fs_begin(&fs, flash, index, sizeof index, queue, sizeof queue)) {
        return 1;
    }
    while (fs.state == JIM_FS_MOUNTING) {
        jim_fs_tick(&fs);
    }
    if (fs.state != JIM_FS_READY) {
        fprintf(stderr, "jimos-yaffs: mount failed\n");
        return 1;
    }
    if (writing) {
        int ok = flush() == 0; /* the mount's cleanups first */
        if (!strcmp(verb, "put") && argc == 5) {
            ok = ok && put(argv[3], argv[4]) == 0;
        } else if (!strcmp(verb, "rm") && argc == 4) {
            ok = ok && jim_fs_remove(&fs, argv[3]) == 0 && flush() == 0;
        } else if (!strcmp(verb, "mv") && argc == 5) { /* disk mode's rename (docs/plans/disk-mode.md) */
            ok = ok && jim_fs_rename(&fs, argv[3], argv[4]) == 0 && flush() == 0;
        } else if (!strcmp(verb, "mkdir") && argc == 4) {
            ok = ok && jim_fs_mkdir(&fs, argv[3]) == 0 && flush() == 0;
        } else if (!strcmp(verb, "gc") && argc == 3) {
            printf("gc: %u blocks erased\n", ok ? jim_fs_collect_all(&fs) : 0u);
            ok = ok && !was_cut && !broke;
        } else {
            ok = 0;
        }
        fclose(image);
        if (!ok) {
            fprintf(stderr, "jimos-yaffs: %s failed%s\n", verb, was_cut ? " (the power cut)" : "");
        }
        return ok ? 0 : 1;
    }
    if (!strcmp(verb, "stat")) {
        jim_fs_stats s;
        jim_fs_stats_of(&fs, &s);
        printf("blocks: %u used, %u free, %u bad, %u checkpoint; %u summaries, %u without (%u gaps)\n", s.blocks_used,
               s.blocks_free, s.blocks_bad, s.blocks_checkpoint, s.summaries, s.no_summary, s.summary_gaps);
        printf("objects %u, data chunks %u, pages live %u dead %u; ECC: %u bits corrected, %u uncorrectable\n",
               s.objects, s.chunks, s.live_pages, s.dead_pages, s.ecc_fixed, s.ecc_failed);
        printf("mount: %u steps, %u reads, %u bytes; %u cleanups queued\n", s.mount_steps, s.mount_reads,
               s.mount_bytes, s.queued_ops);
        return 0;
    }
    if (!strcmp(verb, "tree")) {
        tree("");
        return 0;
    }
    const char *path = argc > 3 ? argv[3] : "";
    if (!strcmp(verb, "ls")) {
        char name[256];
        uint32_t bytes;
        int is_dir;
        for (uint32_t i = 0; jim_fs_list(&fs, path, i, name, sizeof name, &bytes, &is_dir) == 0; i++) {
            printf("%s%s  %u\n", name, is_dir ? "/" : "", bytes);
        }
        return 0;
    }
    if (!strcmp(verb, "cat")) {
        static uint8_t buf[65536];
        for (uint32_t at = 0;;) {
            const int32_t n = jim_fs_read(&fs, path, at, buf, sizeof buf);
            if (n < 0) {
                fprintf(stderr, "jimos-yaffs: %s: no such file, or unreadable at %u\n", path, at);
                return 1;
            }
            if (n == 0) {
                return 0;
            }
            fwrite(buf, 1, (size_t)n, stdout);
            at += (uint32_t)n;
        }
    }
    fprintf(stderr, "jimos-yaffs: unknown verb %s\n", verb);
    return 2;
}
