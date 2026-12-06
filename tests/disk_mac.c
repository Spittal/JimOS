/* Disk mode's disk against a real FAT driver (tools/disk_mac_test.sh; docs/plans/disk-mode.md, stage 2). Host only;
 * not a ctest (it needs macOS's hdiutil).
 *
 *   disk_mac FILES IMAGE OUT 'COMMAND'
 *
 * Builds the filesystem on a NAND in memory from the files under FILES, starts disk mode, writes the volume to IMAGE,
 * runs COMMAND (the script's session on the mounted image), reads IMAGE back and gives the disk every changed sector in
 * a shuffled order, commits, remounts, and writes the filesystem's files to OUT. Then starts disk mode again and writes
 * that volume to IMAGE.2 (for fsck_msdos). */
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "disk.h"
#include "support/nand_ram.h"
#include "yaffs_fs.h"

#define HELD 600u /* 75 MB */

static uint8_t *nand_mem;
static uint8_t index_mem[1536u << 10];
static uint8_t queue_mem[3u << 20];
static nand_ram nand;
static jim_fs fs;
static jim_disk disk;

static void tick_all(void)
{
    for (uint32_t n = 0; n < 40000000u && !jim_fs_idle(&fs); n++) {
        jim_fs_tick(&fs);
    }
}

static int mount(void)
{
    if (jim_fs_begin(&fs, nand_ram_flash(&nand), index_mem, sizeof index_mem, queue_mem, sizeof queue_mem)) {
        return -1;
    }
    for (int i = 0; i < 10000000 && fs.state == JIM_FS_MOUNTING; i++) {
        jim_fs_tick(&fs);
    }
    return fs.state == JIM_FS_READY ? 0 : -1;
}

static uint8_t *slurp(const char *path, long *n)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        return 0;
    }
    fseek(f, 0, SEEK_END);
    *n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc((size_t)*n + 1);
    if (fread(b, 1, (size_t)*n, f) != (size_t)*n) {
        *n = 0;
    }
    fclose(f);
    return b;
}

static void load(const char *host, const char *rel)
{
    DIR *d = opendir(host);
    if (!d) {
        return;
    }
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) {
            continue;
        }
        char h[2048], r[2048];
        snprintf(h, sizeof h, "%s/%s", host, e->d_name);
        snprintf(r, sizeof r, "%s%s%s", rel, *rel ? "/" : "", e->d_name);
        struct stat st;
        stat(h, &st);
        if (S_ISDIR(st.st_mode)) {
            if (jim_fs_mkdir(&fs, r)) {
                fprintf(stderr, "disk_mac: mkdir %s refused\n", r);
            }
            tick_all();
            load(h, r);
        } else {
            long n;
            uint8_t *b = slurp(h, &n);
            if (n < (1 << 20)) {
                if (jim_fs_write(&fs, r, b, (uint32_t)n, 0, 0)) {
                    fprintf(stderr, "disk_mac: write %s refused\n", r);
                }
            } else if (jim_fs_stream_begin(&fs, r, 0) == 0) { /* bigger than the queue: as it grows */
                for (long at = 0; at < n;) {
                    const int32_t took = jim_fs_stream(&fs, b + at, (uint32_t)(n - at));
                    if (took < 0) {
                        fprintf(stderr, "disk_mac: stream %s refused\n", r);
                        break;
                    }
                    at += took;
                    jim_fs_tick(&fs);
                }
                while (jim_fs_stream_end(&fs, 0) == 1) {
                    jim_fs_tick(&fs);
                }
            }
            free(b);
            tick_all();
        }
    }
    closedir(d);
}

static uint8_t buf[4u << 20];

static void export(const char *fsdir, const char *host)
{
    mkdir(host, 0755);
    char name[300];
    uint32_t bytes;
    int is_dir;
    for (uint32_t k = 0; jim_fs_list(&fs, fsdir, k, name, sizeof name, &bytes, &is_dir) == 0; k++) {
        if ((!*fsdir && jim_fs_protected(name)) || !strncmp(name, ".jimos", 6)) {
            continue;
        }
        char p[2048], h[2048];
        snprintf(p, sizeof p, "%s%s%s", fsdir, *fsdir ? "/" : "", name);
        snprintf(h, sizeof h, "%s/%s", host, name);
        if (is_dir) {
            export(p, h);
            continue;
        }
        FILE *f = fopen(h, "wb");
        for (uint32_t at = 0; at < bytes;) {
            const int32_t got = jim_fs_read(&fs, p, at, buf, sizeof buf);
            if (got <= 0) {
                fprintf(stderr, "disk_mac: read %s failed\n", p);
                break;
            }
            fwrite(buf, 1, (size_t)got, f);
            at += (uint32_t)got;
        }
        fclose(f);
    }
}

static int write_image(const char *path, uint8_t *img)
{
    const uint32_t sectors = jim_disk_sectors(&disk);
    if (jim_disk_read(&disk, 0, sectors, img)) {
        fprintf(stderr, "disk_mac: the volume unreadable\n");
        return -1;
    }
    FILE *f = fopen(path, "wb");
    fwrite(img, 512, sectors, f);
    fclose(f);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc != 5) {
        fprintf(stderr, "usage: disk_mac FILES IMAGE OUT 'COMMAND'\n");
        return 2;
    }
    nand_mem = calloc(HELD * 64u, NAND_RAM_PAGE);
    nand_ram_init(&nand, nand_mem, HELD);
    if (mount()) {
        return 1;
    }
    load(argv[1], "");
    jim_fs_collect_all(&fs);
    const uint32_t mem_bytes = jim_disk_memory(HELD * 128u * 1024u);
    uint8_t *mem = malloc(mem_bytes);
    if (jim_disk_begin(&disk, &fs, mem, mem_bytes)) {
        fprintf(stderr, "disk_mac: begin failed\n");
        return 1;
    }
    const uint32_t bytes = jim_disk_sectors(&disk) * 512u;
    uint8_t *orig = malloc(bytes), *work = malloc(bytes);
    if (write_image(argv[2], orig)) {
        return 1;
    }
    printf("disk_mac: %u sectors, %u-byte clusters, room %u KB\n", jim_disk_sectors(&disk), disk.cluster_bytes,
           disk.stats.room_bytes / 1024u);
    fflush(stdout);
    if (system(argv[4]) != 0) {
        fprintf(stderr, "disk_mac: the session failed\n");
        return 1;
    }
    long n;
    uint8_t *back = slurp(argv[2], &n);
    if (!back || (uint32_t)n != bytes) {
        fprintf(stderr, "disk_mac: the image changed size\n");
        return 1;
    }
    memcpy(work, back, bytes);
    /* the changed sectors, in runs of up to 128 (a computer's writes), shuffled */
    static uint32_t runs[1u << 20][2];
    uint32_t count = 0;
    const uint32_t sectors = bytes / 512u;
    for (uint32_t s = 0; s < sectors;) {
        if (!memcmp(orig + s * 512u, work + s * 512u, 512)) {
            s++;
            continue;
        }
        uint32_t len = 1;
        while (s + len < sectors && len < 128u && memcmp(orig + (s + len) * 512u, work + (s + len) * 512u, 512)) {
            len++;
        }
        runs[count][0] = s, runs[count][1] = len;
        count++;
        s += len;
    }
    uint32_t seed = 12345;
    for (uint32_t i = count; i > 1u; i--) {
        seed = seed * 1103515245u + 12345u;
        const uint32_t j = (seed >> 8) % i, a = runs[i - 1][0], b = runs[i - 1][1];
        runs[i - 1][0] = runs[j][0], runs[i - 1][1] = runs[j][1];
        runs[j][0] = a, runs[j][1] = b;
    }
    for (uint32_t i = 0; i < count; i++) {
        uint32_t done = 0;
        while (done < runs[i][1]) {
            const int32_t r = jim_disk_write(&disk, runs[i][0] + done, runs[i][1] - done, work + (runs[i][0] + done) * 512u);
            if (r < 0) {
                fprintf(stderr, "disk_mac: write refused at sector %u\n", runs[i][0] + done);
                return 1;
            }
            done += (uint32_t)r;
            if (done < runs[i][1]) {
                jim_fs_tick(&fs);
            }
        }
    }
    printf("disk_mac: %u runs written, spool %u KB\n", count, disk.stats.spool_bytes / 1024u);
    int r;
    while ((r = jim_disk_commit_step(&disk)) == 1) {
        jim_fs_tick(&fs);
    }
    tick_all();
    printf("disk_mac: commit %d: written %u renamed %u removed %u made %u kept %u errors %u\n", r, disk.stats.written,
           disk.stats.renamed, disk.stats.removed, disk.stats.made, disk.stats.kept, disk.stats.errors);
    if (r != 0 || mount()) {
        return 1;
    }
    export("", argv[3]);
    printf("disk_mac: nand violations %u\n", nand.violations);
    if (nand.violations) {
        return 1;
    }
    if (jim_disk_begin(&disk, &fs, mem, mem_bytes)) {
        fprintf(stderr, "disk_mac: second begin failed\n");
        return 1;
    }
    char second[2048];
    snprintf(second, sizeof second, "%s.2", argv[2]);
    free(orig);
    orig = malloc(jim_disk_sectors(&disk) * 512u);
    return write_image(second, orig) ? 1 : 0;
}
