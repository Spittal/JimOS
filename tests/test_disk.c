/* Disk mode's disk (platform/op1/src/disk.c, docs/further-reading/plans/disk-mode.md) over the filesystem on a NAND in memory. Host
 * only.
 *   the volume as a computer reads it: a FAT16 boot sector, the files under their names (long names, characters FAT
 *     can't hold, names differing only in case), their contents; TE-BOOT's files and the filesystem's own never shown;
 *   then a computer's changes, made here by a small FAT16 writer of the test's own (new files and folders, a rename, a
 *     move, a swap, an edit in place, a delete, a folder renamed, the computer's metadata), written back as sectors in
 *     several orders; the commit; the filesystem must then hold exactly the volume's files, and again after a remount;
 *     the spool and the staging folder gone; nothing breaking the NAND's rules. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "disk.h"
#include "disk_scsi.h"
#include "support/nand_ram.h"
#include "support/test.h"
#include "yaffs_fs.h"

#define HELD 200u

static uint8_t nand_mem[HELD * 64u * NAND_RAM_PAGE];
static uint8_t base_mem[HELD * 64u * NAND_RAM_PAGE];
static uint8_t index_mem[1536u << 10];
static uint8_t queue_mem[3u << 20];
static nand_ram nand;
static jim_fs fs;
static jim_disk disk;
static uint8_t *disk_mem;
static uint8_t *orig, *work;
static uint32_t image_bytes;

static void pattern(uint8_t *p, uint32_t n, uint32_t seed)
{
    for (uint32_t i = 0; i < n; i++) {
        seed = seed * 1103515245u + 12345u;
        p[i] = (uint8_t)(seed >> 16);
    }
}

static int mount(void)
{
    if (jim_fs_begin(&fs, nand_ram_flash(&nand), index_mem, sizeof index_mem, queue_mem, sizeof queue_mem)) {
        return -1;
    }
    for (int i = 0; i < 1000000 && fs.state == JIM_FS_MOUNTING; i++) {
        jim_fs_tick(&fs);
    }
    return fs.state == JIM_FS_READY ? 0 : -1;
}

static void flush(void)
{
    for (uint32_t n = 0; n < 4000000u && !jim_fs_idle(&fs); n++) {
        jim_fs_tick(&fs);
    }
}

/* ---- the fixture: a drive as a user's ---- */

static uint8_t kick[300000], snare[50000], song[7000], deep[40000];

static void fixture(void)
{
    nand_ram_init(&nand, nand_mem, HELD);
    static uint8_t d[JIM_YAFFS_PAGE];
    pattern(d, sizeof d, 1); /* TE-BOOT's files, as TE's code writes them */
    nand_ram_put(&nand, 132, 0, 500, 301, 1, 2048, d);
    nand_ram_header(&nand, 132, 1, 500, 301, JIM_YAFFS_FILE, 1, "OP1_vdk.ldr", 2048);
    nand_ram_put(&nand, 132, 2, 500, 304, 1, 4, d);
    nand_ram_header(&nand, 132, 3, 500, 304, JIM_YAFFS_FILE, 1, "samsung.dat", 4);
    CHECK_EQ_I(mount(), 0);
    pattern(kick, sizeof kick, 2);
    pattern(snare, sizeof snare, 3);
    pattern(song, sizeof song, 4);
    pattern(deep, sizeof deep, 5);
    CHECK_EQ_I(jim_fs_write(&fs, "samples/kick.wav", kick, sizeof kick, 0, 0), 0);
    CHECK_EQ_I(jim_fs_write(&fs, "samples/snare.wav", snare, sizeof snare, 0, 0), 0);
    CHECK_EQ_I(jim_fs_write(&fs, "user/song.txt", song, sizeof song, 0, 0), 0);
    CHECK_EQ_I(jim_fs_write(&fs, "user/Case.txt", "upper", 5, 0, 0), 0);
    CHECK_EQ_I(jim_fs_write(&fs, "user/case.txt", "lower", 5, 0, 0), 0);
    CHECK_EQ_I(jim_fs_write(&fs, "user/what?:no.txt", "odd", 3, 0, 0), 0);
    CHECK_EQ_I(jim_fs_write(&fs, "user/a long name with spaces, \xc3\xbcnic\xc3\xb6" "de.txt", "u", 1, 0, 0), 0);
    CHECK_EQ_I(jim_fs_write(&fs, "user/empty.txt", 0, 0, 0, 0), 0);
    CHECK_EQ_I(jim_fs_write(&fs, "x/y/z/w.bin", deep, sizeof deep, 0, 0), 0);
    CHECK_EQ_I(jim_fs_write(&fs, "x/.jimos.000123.tmp.keep", "t", 1, 0, 0), 0);
    flush();
    memcpy(base_mem, nand_mem, sizeof base_mem);
}

/* ---- a FAT16 volume as a computer sees it (the test's own reader and writer) ---- */

typedef struct {
    uint8_t *img;
    uint32_t spc, cb, reserved, fatsz, root_entries, root_start, data_start, clusters, sectors;
} fat;

static uint32_t g16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t g32(const uint8_t *p) { return g16(p) | g16(p + 2) << 16; }
static void p16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8); }
static void p32(uint8_t *p, uint32_t v) { p16(p, v), p16(p + 2, v >> 16); }

static void fat_open(fat *f, uint8_t *img)
{
    f->img = img;
    f->spc = img[13];
    f->cb = f->spc * 512u;
    f->reserved = g16(img + 14);
    f->root_entries = g16(img + 17);
    f->sectors = g16(img + 19) ? g16(img + 19) : g32(img + 32);
    f->fatsz = g16(img + 22);
    f->root_start = f->reserved + 2u * f->fatsz;
    f->data_start = f->root_start + f->root_entries * 32u / 512u;
    f->clusters = (f->sectors - f->data_start) / f->spc;
}

static uint32_t fat_get(fat *f, uint32_t c) { return g16(f->img + f->reserved * 512u + c * 2u); }
static void fat_set(fat *f, uint32_t c, uint32_t v)
{
    p16(f->img + f->reserved * 512u + c * 2u, v);
    p16(f->img + (f->reserved + f->fatsz) * 512u + c * 2u, v);
}
static uint8_t *cl(fat *f, uint32_t c) { return f->img + (f->data_start + (c - 2u) * f->spc) * 512u; }

static uint32_t fat_alloc(fat *f)
{
    for (uint32_t c = 2; c < f->clusters + 2u; c++) {
        if (fat_get(f, c) == 0) {
            fat_set(f, c, 0xFFFF);
            memset(cl(f, c), 0, f->cb);
            return c;
        }
    }
    CHECK(0);
    return 0;
}

/* Slot k of the directory starting at `first` (0: the root): null past its end (extend: one more cluster). */
static uint8_t *slot(fat *f, uint32_t first, uint32_t k, int extend)
{
    if (first == 0) {
        return k < f->root_entries ? f->img + f->root_start * 512u + k * 32u : 0;
    }
    const uint32_t per = f->cb / 32u;
    uint32_t c = first;
    for (uint32_t i = 0; i < k / per; i++) {
        uint32_t n = fat_get(f, c);
        if (n >= 0xFFF8u) {
            if (!extend) {
                return 0;
            }
            n = fat_alloc(f);
            fat_set(f, c, n);
        }
        c = n;
    }
    return cl(f, c) + (k % per) * 32u;
}

static uint8_t lfn_sum(const uint8_t *sfn)
{
    uint8_t s = 0;
    for (int i = 0; i < 11; i++) {
        s = (uint8_t)(((s & 1u) << 7) + (s >> 1) + sfn[i]);
    }
    return s;
}

static const uint8_t lfn_at[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };

/* The entry named `name` (ASCII, any case) in a directory: its short entry's slot, and its long entries' count. */
static int find_in(fat *f, uint32_t dir, const char *name, uint32_t *at, uint32_t *longs)
{
    char got[300];
    uint32_t n_long = 0;
    int ok = 0;
    for (uint32_t k = 0;; k++) {
        uint8_t *e = slot(f, dir, k, 0);
        if (!e || e[0] == 0) {
            return -1;
        }
        if (e[0] == 0xE5) {
            n_long = 0;
            continue;
        }
        if ((e[11] & 0x3F) == 0x0F) {
            const uint32_t ord = e[0] & 0x3Fu;
            if (e[0] & 0x40) {
                memset(got, 0, sizeof got);
                n_long = 0;
                ok = 1;
            }
            for (uint32_t i = 0; i < 13; i++) {
                const uint32_t u = g16(e + lfn_at[i]);
                got[(ord - 1) * 13 + i] = (char)(u == 0xFFFF ? 0 : u);
            }
            n_long++;
            continue;
        }
        if (e[11] & 0x08) {
            n_long = 0;
            continue;
        }
        char sfn[13];
        uint32_t s = 0;
        for (int i = 0; i < 8 && e[i] != ' '; i++) {
            sfn[s++] = (char)e[i];
        }
        if (e[8] != ' ') {
            sfn[s++] = '.';
            for (int i = 8; i < 11 && e[i] != ' '; i++) {
                sfn[s++] = (char)e[i];
            }
        }
        sfn[s] = 0;
        const char *full = n_long && ok ? got : sfn;
        if (strcasecmp(full, name) == 0) {
            *at = k;
            *longs = n_long;
            return 0;
        }
        n_long = 0;
    }
}

/* The short entry of `path`, and its directory's first cluster. */
static uint8_t *find(fat *f, const char *path, uint32_t *dir_out, uint32_t *at_out, uint32_t *longs_out)
{
    char part[300];
    uint32_t dir = 0;
    uint8_t *e = 0;
    while (*path) {
        uint32_t n = 0;
        while (path[n] && path[n] != '/') {
            n++;
        }
        memcpy(part, path, n);
        part[n] = 0;
        uint32_t at, longs;
        if (find_in(f, dir, part, &at, &longs)) {
            return 0;
        }
        e = slot(f, dir, at, 0);
        if (dir_out) {
            *dir_out = dir, *at_out = at, *longs_out = longs;
        }
        path += n;
        if (*path == '/') {
            path++;
            dir = g16(e + 26);
        }
    }
    return e;
}

static uint32_t sfn_counter;

/* A new entry `name` in directory `dir` (long name unless `short_only`): its short entry. */
static uint8_t *add_entry(fat *f, uint32_t dir, const char *name, uint8_t attr, uint32_t first, uint32_t size,
                          int short_only)
{
    const uint32_t len = (uint32_t)strlen(name), longs = short_only ? 0u : (len + 12u) / 13u, need = longs + 1u;
    uint8_t sfn[11];
    if (short_only) { /* NAME.EXT, upper case */
        memset(sfn, ' ', 11);
        const char *dot = strchr(name, '.');
        for (uint32_t i = 0; name + i != dot && name[i] && i < 8; i++) {
            sfn[i] = (uint8_t)name[i];
        }
        for (uint32_t i = 0; dot && dot[1 + i] && i < 3; i++) {
            sfn[8 + i] = (uint8_t)dot[1 + i];
        }
    } else {
        char s[12];
        snprintf(s, sizeof s, "T~%06u", ++sfn_counter);
        memset(sfn, ' ', 11);
        memcpy(sfn, s, 8);
    }
    for (uint32_t k = 0;; k++) { /* `need` free slots in a row (extending the directory) */
        uint32_t run = 0;
        for (; run < need; run++) {
            uint8_t *e = slot(f, dir, k + run, 1);
            CHECK(e != 0);
            if (!e || (e[0] != 0 && e[0] != 0xE5)) {
                break;
            }
        }
        if (run < need) {
            continue;
        }
        for (uint32_t j = 0; j < longs; j++) {
            uint8_t *e = slot(f, dir, k + j, 1);
            memset(e, 0, 32);
            const uint32_t part = longs - j;
            e[0] = (uint8_t)(part | (j == 0 ? 0x40 : 0));
            e[11] = 0x0F;
            e[13] = lfn_sum(sfn);
            for (uint32_t i = 0; i < 13; i++) {
                const uint32_t c = (part - 1) * 13 + i;
                p16(e + lfn_at[i], c < len ? (uint8_t)name[c] : c == len ? 0 : 0xFFFF);
            }
        }
        uint8_t *e = slot(f, dir, k + longs, 1);
        const int was_end = e[0] == 0;
        memset(e, 0, 32);
        memcpy(e, sfn, 11);
        e[11] = attr;
        p16(e + 26, first);
        p32(e + 28, size);
        (void)was_end;
        return e;
    }
}

static void free_chain(fat *f, uint32_t c)
{
    while (c >= 2 && c < 0xFFF8u) {
        const uint32_t n = fat_get(f, c);
        fat_set(f, c, 0);
        c = n;
    }
}

static void del_entries(fat *f, uint32_t dir, uint32_t at, uint32_t longs)
{
    for (uint32_t j = 0; j <= longs; j++) {
        slot(f, dir, at - longs + j, 0)[0] = 0xE5;
    }
}

static uint32_t dir_of(fat *f, const char *path, const char **name)
{
    const char *slash = strrchr(path, '/');
    *name = slash ? slash + 1 : path;
    if (!slash) {
        return 0;
    }
    char d[300];
    memcpy(d, path, (size_t)(slash - path));
    d[slash - path] = 0;
    uint8_t *e = find(f, d, 0, 0, 0);
    CHECK(e != 0);
    return e ? g16(e + 26) : 0;
}

static void fat_create(fat *f, const char *path, const uint8_t *data, uint32_t n, int short_only)
{
    const char *name;
    const uint32_t dir = dir_of(f, path, &name);
    uint32_t first = 0, prev = 0;
    for (uint32_t at = 0; at < n; at += f->cb) {
        const uint32_t c = fat_alloc(f);
        memcpy(cl(f, c), data + at, n - at < f->cb ? n - at : f->cb);
        if (prev) {
            fat_set(f, prev, c);
        } else {
            first = c;
        }
        prev = c;
    }
    add_entry(f, dir, name, 0x20, first, n, short_only);
}

static void fat_mkdir(fat *f, const char *path)
{
    const char *name;
    const uint32_t dir = dir_of(f, path, &name);
    const uint32_t c = fat_alloc(f);
    uint8_t *e = cl(f, c);
    memcpy(e, ".          ", 11);
    e[11] = 0x10;
    p16(e + 26, c);
    memcpy(e + 32, "..         ", 11);
    e[43] = 0x10;
    p16(e + 58, dir);
    add_entry(f, dir, name, 0x10, c, 0, 0);
}

static void fat_remove(fat *f, const char *path)
{
    uint32_t dir, at, longs;
    uint8_t *e = find(f, path, &dir, &at, &longs);
    CHECK(e != 0);
    if (e) {
        free_chain(f, g16(e + 26));
        del_entries(f, dir, at, longs);
    }
}

static void fat_rename(fat *f, const char *from, const char *to)
{
    uint32_t dir, at, longs;
    uint8_t *e = find(f, from, &dir, &at, &longs);
    CHECK(e != 0);
    if (!e) {
        return;
    }
    const uint8_t attr = e[11];
    const uint32_t first = g16(e + 26), size = g32(e + 28);
    del_entries(f, dir, at, longs);
    const char *name;
    const uint32_t into = dir_of(f, to, &name);
    add_entry(f, into, name, attr, first, size, 0);
    if ((attr & 0x10) && first) {
        p16(cl(f, first) + 58, into); /* its ".." */
    }
}

/* Bytes of an existing file rewritten in place (within its size). */
static void fat_edit(fat *f, const char *path, uint32_t off, const uint8_t *data, uint32_t n)
{
    uint8_t *e = find(f, path, 0, 0, 0);
    CHECK(e != 0);
    uint32_t c = g16(e + 26);
    for (uint32_t i = 0; i < off / f->cb; i++) {
        c = fat_get(f, c);
    }
    uint32_t within = off % f->cb;
    while (n) {
        const uint32_t take = f->cb - within < n ? f->cb - within : n;
        memcpy(cl(f, c) + within, data, take);
        data += take, n -= take, within = 0;
        c = fat_get(f, c);
    }
}

/* ---- the volume's files, and the filesystem's, as one listing to compare ---- */

typedef struct {
    char path[600];
    uint32_t size, sum;
    int dir;
} item;

static item vol_items[512], fs_items[512];
static uint32_t vol_n, fs_n;

static uint32_t sum(const uint8_t *p, uint32_t n)
{
    uint32_t h = 0x811C9DC5u;
    for (uint32_t i = 0; i < n; i++) {
        h = (h ^ p[i]) * 0x01000193u;
    }
    return h;
}

static int metadata(const char *name)
{
    return jim_disk_metadata(name);
}

static uint8_t file_buf[1u << 20];

static void walk_volume(fat *f, uint32_t dir, const char *prefix)
{
    char got[300];
    uint16_t units[300];
    uint32_t n_long = 0;
    for (uint32_t k = 0;; k++) {
        uint8_t *e = slot(f, dir, k, 0);
        if (!e || e[0] == 0) {
            return;
        }
        if (e[0] == 0xE5) {
            n_long = 0;
            continue;
        }
        if ((e[11] & 0x3F) == 0x0F) {
            const uint32_t ord = e[0] & 0x3Fu;
            if (e[0] & 0x40) {
                memset(got, 0, sizeof got);
                memset(units, 0, sizeof units);
            }
            for (uint32_t i = 0; i < 13; i++) {
                const uint32_t u = g16(e + lfn_at[i]);
                got[(ord - 1) * 13 + i] = (char)(u == 0xFFFF ? 0 : u);
                units[(ord - 1) * 13 + i] = (uint16_t)(u == 0xFFFF ? 0 : u);
            }
            n_long++;
            continue;
        }
        if ((e[11] & 0x08) || e[0] == '.') {
            n_long = 0;
            continue;
        }
        char name[300];
        if (n_long) {
            strcpy(name, got);
            uint32_t o = 0; /* the long name's UTF-16 (kept in got's units) as UTF-8 */
            for (uint32_t i = 0; i < 260 && units[i] && units[i] != 0xFFFF; i++) {
                const uint32_t u = units[i];
                if (u < 0x80) {
                    name[o++] = (char)u;
                } else if (u < 0x800) {
                    name[o++] = (char)(0xC0 | u >> 6), name[o++] = (char)(0x80 | (u & 0x3F));
                } else {
                    name[o++] = (char)(0xE0 | u >> 12), name[o++] = (char)(0x80 | (u >> 6 & 0x3F));
                    name[o++] = (char)(0x80 | (u & 0x3F));
                }
            }
            name[o] = 0;
        } else {
            uint32_t s = 0;
            for (int i = 0; i < 8 && e[i] != ' '; i++) {
                name[s++] = (char)e[i];
            }
            if (e[8] != ' ') {
                name[s++] = '.';
                for (int i = 8; i < 11 && e[i] != ' '; i++) {
                    name[s++] = (char)e[i];
                }
            }
            name[s] = 0;
        }
        n_long = 0;
        if (metadata(name)) {
            continue;
        }
        item *it = &vol_items[vol_n++];
        snprintf(it->path, sizeof it->path, "%s%s", prefix, name);
        it->dir = (e[11] & 0x10) != 0;
        it->size = it->dir ? 0 : g32(e + 28);
        it->sum = 0;
        if (it->dir) {
            char p[600];
            snprintf(p, sizeof p, "%s/", it->path);
            walk_volume(f, g16(e + 26), p);
        } else {
            uint32_t c = g16(e + 26), left = it->size, at = 0;
            while (left) {
                const uint32_t take = left < f->cb ? left : f->cb;
                memcpy(file_buf + at, cl(f, c), take);
                at += take, left -= take;
                c = fat_get(f, c);
            }
            it->sum = sum(file_buf, it->size);
        }
    }
}

/* The filesystem's files as the volume shows them (names unchanged where FAT can hold them). */
static void walk_fs(const char *dir, const char *prefix)
{
    char name[300];
    uint32_t bytes;
    int is_dir;
    for (uint32_t k = 0; jim_fs_list(&fs, dir, k, name, sizeof name, &bytes, &is_dir) == 0; k++) {
        if ((!*dir && jim_fs_protected(name)) || !strncmp(name, ".jimos", 6)) {
            continue;
        }
        item *it = &fs_items[fs_n++];
        snprintf(it->path, sizeof it->path, "%s%s", prefix, name);
        it->dir = is_dir;
        it->size = is_dir ? 0 : bytes;
        it->sum = 0;
        char p[600];
        snprintf(p, sizeof p, "%s%s%s", dir, *dir ? "/" : "", name);
        if (is_dir) {
            char q[600];
            snprintf(q, sizeof q, "%s/", it->path);
            walk_fs(p, q);
        } else {
            CHECK_EQ_I(jim_fs_read(&fs, p, 0, file_buf, sizeof file_buf), (int)bytes);
            it->sum = sum(file_buf, bytes);
        }
    }
}

static int by_path(const void *a, const void *b)
{
    return strcmp(((const item *)a)->path, ((const item *)b)->path);
}

/* The filesystem holds the volume's files (names compared as given: `shown` maps the ones FAT can't hold). */
static int same_tree(void)
{
    qsort(vol_items, vol_n, sizeof(item), by_path);
    qsort(fs_items, fs_n, sizeof(item), by_path);
    int ok = vol_n == fs_n;
    for (uint32_t i = 0; ok && i < vol_n; i++) {
        ok = !strcmp(vol_items[i].path, fs_items[i].path) && vol_items[i].dir == fs_items[i].dir &&
             vol_items[i].size == fs_items[i].size && vol_items[i].sum == fs_items[i].sum;
        if (!ok) {
            fprintf(stderr, "      volume %s (%u) / filesystem %s (%u)\n", vol_items[i].path, vol_items[i].size,
                    fs_items[i].path, fs_items[i].size);
        }
    }
    if (vol_n != fs_n) {
        fprintf(stderr, "      volume %u entries, filesystem %u\n", vol_n, fs_n);
        for (uint32_t i = 0; i < vol_n; i++) {
            fprintf(stderr, "        v %s\n", vol_items[i].path);
        }
        for (uint32_t i = 0; i < fs_n; i++) {
            fprintf(stderr, "        f %s\n", fs_items[i].path);
        }
    }
    return ok;
}

/* ---- the tests ---- */

static void read_image(void)
{
    image_bytes = jim_disk_sectors(&disk) * 512u;
    CHECK_EQ_I(jim_disk_read(&disk, 0, jim_disk_sectors(&disk), orig), 0);
    memcpy(work, orig, image_bytes);
}

static void start(void)
{
    memcpy(nand_mem, base_mem, sizeof base_mem);
    CHECK_EQ_I(mount(), 0);
    CHECK_EQ_I(jim_disk_begin(&disk, &fs, disk_mem, jim_disk_memory(HELD * 128u * 1024u)), 0);
    read_image();
}

static void test_volume(void)
{
    fixture();
    start();
    fat f;
    fat_open(&f, orig);
    CHECK_EQ_I(orig[510], 0x55);
    CHECK_EQ_I(orig[511], 0xAA);
    CHECK(f.clusters >= 4085u && f.clusters <= 65524u); /* FAT16 */
    CHECK_EQ_I(memcmp(orig + 54, "FAT16   ", 8), 0);
    CHECK(find(&f, "OP1_vdk.ldr", 0, 0, 0) == 0); /* TE-BOOT's files: not shown */
    CHECK(find(&f, "samsung.dat", 0, 0, 0) == 0);
    CHECK(find(&f, "x/.jimos.000123.tmp.keep", 0, 0, 0) == 0);
    uint8_t *e = find(&f, "samples/kick.wav", 0, 0, 0);
    CHECK(e != 0);
    if (!e) {
        for (uint32_t k = 0; k < 24; k++) {
            const uint8_t *x = slot(&f, 0, k, 0);
            fprintf(stderr, "  root %2u: %02x '%.11s' attr %02x first %u size %u\n", k, x[0],
                    (x[11] & 0x3F) == 0x0F ? "(long)" : (const char *)x, x[11], g16(x + 26), g32(x + 28));
        }
        fprintf(stderr, "  objects %u root children %u child0 %u\n", disk.count, disk.objects[0].children, disk.objects[0].child);
        char nm[64]; uint32_t by; int isd;
        for (uint32_t k = 0; jim_fs_list(&fs, "", k, nm, sizeof nm, &by, &isd) == 0; k++) fprintf(stderr, "  fs: %s\n", nm);
        fprintf(stderr, "  spc %u reserved %u fatsz %u root %u data %u clusters %u\n", f.spc, f.reserved, f.fatsz,
                f.root_entries, f.data_start, f.clusters);
        return;
    }
    CHECK_EQ_I(g32(e + 28), sizeof kick);
    CHECK(find(&f, "user/what_:no.txt", 0, 0, 0) == 0);
    CHECK(find(&f, "user/what__no.txt", 0, 0, 0) != 0); /* what FAT can't hold, as '_' */
    vol_n = fs_n = 0;
    walk_volume(&f, 0, "");
    uint32_t cases = 0;
    for (uint32_t i = 0; i < vol_n; i++) {
        cases += !strcmp(vol_items[i].path, "user/Case.txt") || !strcmp(vol_items[i].path, "user/case (2).txt");
        if (!strcmp(vol_items[i].path, "samples/kick.wav")) {
            CHECK_EQ_I(vol_items[i].sum, sum(kick, sizeof kick));
        }
        if (!strcmp(vol_items[i].path, "x/y/z/w.bin")) {
            CHECK_EQ_I(vol_items[i].sum, sum(deep, sizeof deep));
        }
    }
    CHECK_EQ_I(cases, 2); /* names differing only in case, made unique */
    CHECK_EQ_I(vol_n, 14); /* 5 folders, 9 files: none hidden but the 3 */
    CHECK(disk.stats.room_bytes > (2u << 20));
    CHECK_EQ_I(nand.violations, 0);
}

/* A computer's session on the volume: every kind of change. */
static void changes(fat *f)
{
    static uint8_t fresh[120000], edit[3000];
    pattern(fresh, sizeof fresh, 9);
    pattern(edit, sizeof edit, 10);
    fat_mkdir(f, "new folder");
    fat_create(f, "new folder/fresh sample.wav", fresh, sizeof fresh, 0);
    fat_create(f, "README.TXT", (const uint8_t *)"short name only", 15, 1);
    fat_rename(f, "samples/snare.wav", "samples/snare renamed.wav");   /* a rename */
    fat_rename(f, "user/song.txt", "new folder/song.txt");             /* a move */
    fat_rename(f, "samples/kick.wav", "samples/tmp.wav");              /* a swap: kick <-> w.bin */
    fat_rename(f, "x/y/z/w.bin", "samples/kick.wav");
    fat_rename(f, "samples/tmp.wav", "x/y/z/w.bin");
    fat_edit(f, "samples/snare renamed.wav", 20000, edit, sizeof edit); /* an edit in place */
    fat_remove(f, "user/Case.txt");                                     /* a delete */
    fat_rename(f, "x/y", "x/why");                                      /* a folder renamed */
    fat_create(f, "._fresh sample.wav", (const uint8_t *)"apple", 5, 0); /* the computer's metadata */
    fat_mkdir(f, ".fseventsd");
    fat_create(f, ".fseventsd/0001", (const uint8_t *)"events", 6, 0);
    fat_mkdir(f, "empty folder");
    fat_remove(f, "user/what__no.txt");
    fat_create(f, "user/what__no.txt", (const uint8_t *)"replaced", 8, 0); /* a new file in its place */
}

/* The changed sectors back to the disk, in runs of up to 64 sectors, in an order given by `seed` (0: as they come). */
static void write_back(uint32_t seed)
{
    static uint32_t runs[200000][2];
    uint32_t n = 0;
    const uint32_t sectors = image_bytes / 512u;
    for (uint32_t s = 0; s < sectors;) {
        if (!memcmp(orig + s * 512u, work + s * 512u, 512)) {
            s++;
            continue;
        }
        uint32_t len = 1;
        while (s + len < sectors && len < 64u && memcmp(orig + (s + len) * 512u, work + (s + len) * 512u, 512)) {
            len++;
        }
        runs[n][0] = s, runs[n][1] = len;
        n++;
        s += len;
    }
    for (uint32_t i = n; seed && i > 1u; i--) { /* shuffled */
        seed = seed * 1103515245u + 12345u;
        const uint32_t j = (seed >> 8) % i;
        uint32_t t0 = runs[i - 1][0], t1 = runs[i - 1][1];
        runs[i - 1][0] = runs[j][0], runs[i - 1][1] = runs[j][1];
        runs[j][0] = t0, runs[j][1] = t1;
    }
    for (uint32_t i = 0; i < n; i++) {
        uint32_t done = 0;
        for (int tries = 0; done < runs[i][1] && tries < 100000; tries++) {
            const int32_t r = jim_disk_write(&disk, runs[i][0] + done, runs[i][1] - done, work + (runs[i][0] + done) * 512u);
            CHECK(r >= 0);
            if (r < 0) {
                return;
            }
            done += (uint32_t)r;
            if (done < runs[i][1]) {
                jim_fs_tick(&fs); /* the spool's queue full: let it drain */
            }
        }
    }
    /* what the computer reads back is what it wrote */
    static uint8_t back[64u * 512u];
    for (uint32_t i = 0; i < n; i++) {
        CHECK_EQ_I(jim_disk_read(&disk, runs[i][0], runs[i][1], back), 0);
        CHECK(!memcmp(back, work + runs[i][0] * 512u, runs[i][1] * 512u));
    }
}

static void commit(void)
{
    int r;
    uint32_t steps = 0;
    while ((r = jim_disk_commit_step(&disk)) == 1 && steps < 10000000u) {
        jim_fs_tick(&fs);
        steps++;
    }
    CHECK_EQ_I(r, 0);
    flush();
}

static void test_changes(void)
{
    static const uint32_t seeds[] = { 0, 1, 77, 31337 };
    for (uint32_t s = 0; s < sizeof seeds / sizeof seeds[0]; s++) {
        start();
        fat f;
        fat_open(&f, work);
        changes(&f);
        vol_n = 0;
        walk_volume(&f, 0, "");
        write_back(seeds[s]);
        commit();
        CHECK_EQ_I(disk.stats.errors, 0);
        fs_n = 0;
        walk_fs("", "");
        /* the names FAT couldn't hold come back as they were; the volume shows them changed */
        for (uint32_t i = 0; i < fs_n; i++) {
            if (!strcmp(fs_items[i].path, "user/case.txt")) {
                strcpy(fs_items[i].path, "user/case (2).txt");
            }
        }
        CHECK(same_tree());
        CHECK_EQ_I(jim_fs_read(&fs, ".jimos-disk", 0, file_buf, 1), -1); /* the spool and staging gone */
        char name[64];
        CHECK_EQ_I(jim_fs_list(&fs, ".jimos-disk", 0, name, sizeof name, 0, 0), -1);
        CHECK_EQ_I(jim_fs_read(&fs, "OP1_vdk.ldr", 0, file_buf, 4096), 2048);
        /* written: the new sample, README, the edited snare, the replaced odd name; renamed: the swap's two, the move;
         * removed: Case.txt, the odd name's old file, x/y/z and x/y, the edited snare's old name */
        CHECK_EQ_I(disk.stats.written, 4);
        CHECK_EQ_I(disk.stats.renamed, 3);
        CHECK_EQ_I(disk.stats.made, 2);
        CHECK_EQ_I(mount(), 0); /* and after a remount */
        fs_n = 0;
        walk_fs("", "");
        for (uint32_t i = 0; i < fs_n; i++) {
            if (!strcmp(fs_items[i].path, "user/case.txt")) {
                strcpy(fs_items[i].path, "user/case (2).txt");
            }
        }
        CHECK(same_tree());
        CHECK_EQ_I(fs.op_count, 0);
        CHECK_EQ_I(nand.violations, 0);
    }
}

/* Nothing changed: the commit changes nothing on the NAND. */
static void test_untouched(void)
{
    start();
    commit();
    CHECK_EQ_I(disk.stats.errors, 0);
    CHECK_EQ_I(disk.stats.written + disk.stats.renamed + disk.stats.removed + disk.stats.made, 0);
}

/* The SCSI commands a computer's driver sends (disk_scsi.c), over the same disk. */
static void test_scsi(void)
{
    start();
    static jim_scsi s;
    jim_scsi_init(&s, &disk);
    uint8_t out[4096];
    const uint8_t inquiry[6] = { 0x12, 0, 0, 0, 36, 0 };
    CHECK_EQ_I(jim_scsi_command(&s, inquiry, 6, 36), JIM_SCSI_IN);
    CHECK_EQ_I(jim_scsi_in(&s, out, sizeof out), 36);
    CHECK_EQ_I(out[1], 0x80); /* removable */
    CHECK(!memcmp(out + 8, "JimOS", 5));
    CHECK_EQ_I(jim_scsi_status(&s), 0);
    const uint8_t tur[6] = { 0 };
    CHECK_EQ_I(jim_scsi_command(&s, tur, 6, 0), JIM_SCSI_NONE);
    CHECK_EQ_I(jim_scsi_status(&s), 0);
    const uint8_t capacity[10] = { 0x25 };
    CHECK_EQ_I(jim_scsi_command(&s, capacity, 10, 8), JIM_SCSI_IN);
    CHECK_EQ_I(jim_scsi_in(&s, out, sizeof out), 8);
    CHECK_EQ_I((uint32_t)out[0] << 24 | (uint32_t)out[1] << 16 | (uint32_t)out[2] << 8 | out[3],
               jim_disk_sectors(&disk) - 1u);
    CHECK_EQ_I(out[6] << 8 | out[7], 512);
    const uint8_t read[10] = { 0x28, 0, 0, 0, 0, 0, 0, 0, 8, 0 }; /* sectors 0-7 */
    CHECK_EQ_I(jim_scsi_command(&s, read, 10, 4096), JIM_SCSI_IN);
    CHECK_EQ_I(jim_scsi_in(&s, out, sizeof out), 4096);
    CHECK_EQ_I(jim_scsi_in(&s, out + 4096 - 512, 512), 0); /* no more */
    CHECK(!memcmp(out, orig, 512 * 7)); /* (the last sector overwritten by the check above: not compared) */
    /* a write to a free cluster, read back */
    fat f;
    fat_open(&f, orig);
    const uint32_t lba = f.data_start + (f.clusters - 1u) * f.spc; /* (the last cluster: marked bad, still writable) */
    const uint8_t write[10] = { 0x2A, 0, (uint8_t)(lba >> 24), (uint8_t)(lba >> 16), (uint8_t)(lba >> 8), (uint8_t)lba,
                                0, 0, 1, 0 };
    uint8_t sector[512];
    pattern(sector, sizeof sector, 11);
    CHECK_EQ_I(jim_scsi_command(&s, write, 10, 512), JIM_SCSI_OUT);
    CHECK_EQ_I(jim_scsi_out(&s, sector, 512), 1);
    CHECK_EQ_I(jim_scsi_status(&s), 0);
    const uint8_t read1[10] = { 0x28, 0, (uint8_t)(lba >> 24), (uint8_t)(lba >> 16), (uint8_t)(lba >> 8), (uint8_t)lba,
                                0, 0, 1, 0 };
    CHECK_EQ_I(jim_scsi_command(&s, read1, 10, 512), JIM_SCSI_IN);
    CHECK_EQ_I(jim_scsi_in(&s, out, 512), 512);
    CHECK(!memcmp(out, sector, 512));
    /* past the end: check condition, the sense says why, once */
    const uint8_t past[10] = { 0x28, 0, 0x7F, 0xFF, 0xFF, 0, 0, 0, 1, 0 };
    CHECK_EQ_I(jim_scsi_command(&s, past, 10, 512), JIM_SCSI_IN);
    CHECK_EQ_I(jim_scsi_status(&s), 1);
    const uint8_t request[6] = { 0x03, 0, 0, 0, 18, 0 };
    CHECK_EQ_I(jim_scsi_command(&s, request, 6, 18), JIM_SCSI_IN);
    CHECK_EQ_I(jim_scsi_in(&s, out, sizeof out), 18);
    CHECK_EQ_I(out[2], 0x05);
    CHECK_EQ_I(out[12], 0x21);
    CHECK_EQ_I(jim_scsi_command(&s, request, 6, 18), JIM_SCSI_IN);
    CHECK_EQ_I(jim_scsi_in(&s, out, sizeof out), 18);
    CHECK_EQ_I(out[2], 0);
    const uint8_t unknown[6] = { 0xC5, 0, 0, 0, 0, 0 };
    CHECK_EQ_I(jim_scsi_command(&s, unknown, 6, 0), JIM_SCSI_NONE);
    CHECK_EQ_I(jim_scsi_status(&s), 1);
    /* an eject: the medium is gone */
    const uint8_t eject[6] = { 0x1B, 0, 0, 0, 0x02, 0 };
    CHECK_EQ_I(jim_scsi_command(&s, eject, 6, 0), JIM_SCSI_NONE);
    CHECK_EQ_I(s.ejected, 1);
    CHECK_EQ_I(jim_scsi_command(&s, tur, 6, 0), JIM_SCSI_NONE);
    CHECK_EQ_I(jim_scsi_status(&s), 1);
    CHECK_EQ_I(jim_scsi_command(&s, request, 6, 18), JIM_SCSI_IN);
    CHECK_EQ_I(jim_scsi_in(&s, out, sizeof out), 18);
    CHECK_EQ_I(out[2], 0x02);
    CHECK_EQ_I(out[12], 0x3A);
}

int main(void)
{
    disk_mem = malloc(jim_disk_memory(HELD * 128u * 1024u));
    orig = malloc(64u << 20);
    work = malloc(64u << 20);
    RUN(test_volume);
    RUN(test_untouched);
    RUN(test_changes);
    RUN(test_scsi);
    return test_summary();
}
