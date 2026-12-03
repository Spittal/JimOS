/*
 * jimos-yaffs: the unit's YAFFS2 reader (platform/op1/src/yaffs_read.c) over an op1emu NAND image, on this computer
 * (M7 storage stage 3). The image: every page's 2048 bytes of data, block after block, then every page's 64 spare
 * bytes (op1emu's layout). Reads only.
 *
 *   jimos-yaffs IMAGE stat            what the mount found
 *   jimos-yaffs IMAGE ls [PATH]       a directory's entries (default /), with sizes
 *   jimos-yaffs IMAGE tree            every live object's path
 *   jimos-yaffs IMAGE cat PATH        a file's bytes to stdout
 * Writing (yaffs_write.c), the image changed in place (work on a copy):
 *   jimos-yaffs IMAGE put DIR NAME FILE   a new file NAME in DIR holding FILE's bytes
 *   jimos-yaffs IMAGE mkdir DIR NAME      a new directory
 *   jimos-yaffs IMAGE rm PATH             removes a file or an empty directory
 *   jimos-yaffs IMAGE gc                  JimOS's garbage collection: its dead blocks erased
 * JIMOS_YAFFS_CUT=N stops the flash after N erases and programs, as a power cut would (the tool then fails).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "yaffs_read.h"
#include "yaffs_write.h"

#define PAGE 2048u
#define SPARE 64u
#define PAGES 64u

static FILE *image;

static int read_page(void *ctx, uint32_t block, uint32_t page, uint32_t column, uint8_t *out, uint32_t n)
{
    (void)ctx;
    const uint64_t index = (uint64_t)block * PAGES + page;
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

/* The NAND's rules: an erase sets a block to 0xFF; a program only into an erased page; nothing below block 132. */
static long cut = -1; /* JIMOS_YAFFS_CUT */

static int image_erase(void *ctx, uint32_t block)
{
    (void)ctx;
    if (cut == 0) {
        return -1;
    }
    cut -= cut > 0;
    static uint8_t ff[PAGE * PAGES];
    memset(ff, 0xFF, sizeof ff);
    if (block < JIM_YAFFS_FIRST_BLOCK || block >= JIM_YAFFS_BLOCKS) {
        return -1;
    }
    const uint64_t index = (uint64_t)block * PAGES;
    if (fseeko(image, (off_t)(index * PAGE), SEEK_SET) || fwrite(ff, 1, PAGE * PAGES, image) != PAGE * PAGES ||
        fseeko(image, (off_t)((uint64_t)JIM_YAFFS_BLOCKS * PAGES * PAGE + index * SPARE), SEEK_SET) ||
        fwrite(ff, 1, SPARE * PAGES, image) != SPARE * PAGES) {
        return -1;
    }
    return 0;
}

static int image_program(void *ctx, uint32_t block, uint32_t page, const uint8_t *data, const uint8_t *spare)
{
    if (cut == 0) {
        return -1;
    }
    cut -= cut > 0;
    uint8_t old[PAGE + SPARE];
    if (block < JIM_YAFFS_FIRST_BLOCK || read_page(ctx, block, page, 0, old, PAGE + SPARE)) {
        return -1;
    }
    for (uint32_t i = 0; i < PAGE + SPARE; i++) {
        if (old[i] != 0xFFu) {
            fprintf(stderr, "jimos-yaffs: block %u page %u programmed twice\n", block, page);
            return -1;
        }
    }
    const uint64_t index = (uint64_t)block * PAGES + page;
    if (fseeko(image, (off_t)(index * PAGE), SEEK_SET) || fwrite(data, 1, PAGE, image) != PAGE ||
        fseeko(image, (off_t)((uint64_t)JIM_YAFFS_BLOCKS * PAGES * PAGE + index * SPARE), SEEK_SET) ||
        fwrite(spare, 1, SPARE, image) != SPARE) {
        return -1;
    }
    return 0;
}

static void print_path(const jim_yaffs *fs, uint32_t id)
{
    const jim_yaffs_object *o = jim_yaffs_object_of(fs, id);
    if (!o || id == JIM_YAFFS_ROOT) {
        return;
    }
    print_path(fs, o->parent);
    printf("/%s", jim_yaffs_name(fs, o));
}

static void tree(const jim_yaffs *fs, uint32_t dir)
{
    for (uint32_t i = 0;; i++) {
        const uint32_t id = jim_yaffs_entry(fs, dir, i);
        if (!id) {
            return;
        }
        const jim_yaffs_object *o = jim_yaffs_object_of(fs, id);
        print_path(fs, id);
        if (o->type == JIM_YAFFS_DIR) {
            printf("/\n");
            tree(fs, id);
        } else {
            printf("  %u\n", o->size);
        }
    }
}

int main(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "usage: jimos-yaffs IMAGE stat | ls [PATH] | tree | cat PATH\n");
        return 2;
    }
    const char *verb = argv[2];
    const int writing = !strcmp(verb, "put") || !strcmp(verb, "mkdir") || !strcmp(verb, "rm") || !strcmp(verb, "gc");
    image = fopen(argv[1], writing ? "r+b" : "rb");
    if (!image) {
        perror(argv[1]);
        return 1;
    }
    static uint8_t memory[8u << 20];
    static jim_yaffs fs;
    if (jim_yaffs_mount(&fs, read_page, 0, memory, sizeof memory)) {
        fprintf(stderr, "jimos-yaffs: mount failed\n");
        return 1;
    }
    if (writing) {
        cut = getenv("JIMOS_YAFFS_CUT") ? atol(getenv("JIMOS_YAFFS_CUT")) : -1;
        static jim_yaffs_writer w;
        jim_yaffs_writer_init(&w, &fs, (jim_yaffs_flash){ image_erase, image_program, 0 });
        int ok = 0;
        if (!strcmp(verb, "put") && argc == 6) {
            FILE *in = fopen(argv[5], "rb");
            static uint8_t data[64u << 20];
            const size_t n = in ? fread(data, 1, sizeof data, in) : 0;
            ok = in && jim_yaffs_create(&w, argv[3], argv[4], data, (uint32_t)n) != 0;
        } else if (!strcmp(verb, "mkdir") && argc == 5) {
            ok = jim_yaffs_mkdir(&w, argv[3], argv[4]) != 0;
        } else if (!strcmp(verb, "rm") && argc == 4) {
            ok = jim_yaffs_remove(&w, argv[3]) == 0;
        } else if (!strcmp(verb, "gc") && argc == 3) {
            int r = 0, erased = 0;
            for (uint32_t i = 0; i < JIM_YAFFS_BLOCKS && r >= 0; i++) {
                r = jim_yaffs_collect(&w);
                erased += r > 0;
            }
            ok = r >= 0;
            printf("gc: %d blocks erased\n", erased);
        }
        fclose(image);
        if (!ok) {
            fprintf(stderr, "jimos-yaffs: %s failed\n", verb);
        }
        return ok ? 0 : 1;
    }
    if (!strcmp(verb, "stat")) {
        printf("blocks: %u used, %u free, %u retired, %u checkpoint; %u summaries (%u gaps)\n", fs.blocks_used, fs.blocks_free,
               fs.blocks_retired, fs.blocks_checkpoint, fs.summaries, fs.summary_gaps);
        printf("objects %u, data chunks %u, ECC: %u bits corrected, %u pages uncorrectable\n", fs.object_count,
               fs.chunks, fs.ecc_fixed, fs.ecc_failed);
        return 0;
    }
    if (!strcmp(verb, "tree")) {
        tree(&fs, JIM_YAFFS_ROOT);
        return 0;
    }
    const uint32_t id = jim_yaffs_lookup(&fs, argc > 3 ? argv[3] : "/");
    const jim_yaffs_object *o = jim_yaffs_object_of(&fs, id);
    if (!o) {
        fprintf(stderr, "jimos-yaffs: no such path\n");
        return 1;
    }
    if (!strcmp(verb, "ls")) {
        for (uint32_t i = 0;; i++) {
            const uint32_t e = jim_yaffs_entry(&fs, id, i);
            if (!e) {
                return 0;
            }
            const jim_yaffs_object *c = jim_yaffs_object_of(&fs, e);
            printf("%s%s  %u\n", jim_yaffs_name(&fs, c), c->type == JIM_YAFFS_DIR ? "/" : "", c->size);
        }
    }
    if (!strcmp(verb, "cat")) {
        static uint8_t buf[65536];
        for (uint32_t at = 0;;) {
            const int32_t n = jim_yaffs_read(&fs, id, at, buf, sizeof buf);
            if (n < 0) {
                fprintf(stderr, "jimos-yaffs: read failed at %u\n", at);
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
