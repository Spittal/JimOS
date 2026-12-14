/* Disk mode's disk (disk.h, docs/further-reading/plans/disk-mode.md). Portable C over the filesystem's calls; main loop only. The FAT
 * layout follows Microsoft's FAT specification (the "FAT: General Overview of On-Disk Format", 1.03): the BPB, the
 * FAT16 entry values, long-name entries and their checksum, the short-name rules. */
#include "disk.h"

#include "jim/module.h"

#define SECTOR JIM_DISK_SECTOR
#define FAT16_MIN 4085u  /* fewer clusters: FAT12 (the specification's cluster-count rule) */
#define FAT16_MAX 65524u
#define BAD 0xFFF7u
#define END 0xFFFFu
#define ATTR_DIR 0x10u
#define ATTR_ARCHIVE 0x20u
#define ATTR_LABEL 0x08u
#define ATTR_LONG 0x0Fu
#define DATE ((uint16_t)((2026u - 1980u) << 9 | 1u << 5 | 1u)) /* 2026-01-01: the filesystem keeps no times */
#define SPOOL_DIR ".jimos-disk"
#define STAGE_DIR ".jimos-disk/stage"
#define MARGIN (2u << 20) /* the NAND's room kept beyond the reserve: headers, the staging folder's */

enum { P_FLUSH, P_FLUSH_WAIT, P_PARSE, P_MATCH, P_STAGE, P_STAGE_WAIT, P_AWAY, P_AWAY_WAIT, P_REMOVE, P_RMDIR,
       P_REMOVE_WAIT, P_MKDIR, P_PLACE, P_PLACE_WAIT, P_CLEAN, P_CLEAN_DIRS, P_CLEAN_WAIT, P_DONE };
enum { E_NEW, E_SKIP, E_STAGED, E_FAILED };

/* ---- small helpers ---- */

JIM_COLD static void copy(void *to, const void *from, uint32_t n)
{
    uint8_t *t = to;
    const uint8_t *f = from;
    while (n--) {
        *t++ = *f++;
    }
}

JIM_COLD static void fill(void *to, uint8_t v, uint32_t n)
{
    uint8_t *t = to;
    while (n--) {
        *t++ = v;
    }
}

JIM_COLD static uint32_t length(const char *s)
{
    uint32_t n = 0;
    while (s[n]) {
        n++;
    }
    return n;
}

JIM_COLD static int same(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++, b++;
    }
    return *a == *b;
}

JIM_COLD static int starts(const char *s, const char *prefix)
{
    while (*prefix && *s == *prefix) {
        s++, prefix++;
    }
    return !*prefix;
}

JIM_COLD static uint8_t upper(uint8_t c)
{
    return c >= 'a' && c <= 'z' ? (uint8_t)(c - 32) : c;
}

static void put16(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *p, uint32_t v)
{
    put16(p, v);
    put16(p + 2, v >> 16);
}

static uint32_t get16(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8;
}

static uint32_t get32(const uint8_t *p)
{
    return get16(p) | get16(p + 2) << 16;
}

JIM_COLD static uint32_t hash(const char *s)
{
    uint32_t h = 0x811C9DC5u;
    while (*s) {
        h = (h ^ (uint8_t)*s++) * 0x01000193u;
    }
    return h;
}

JIM_COLD static void append(char *to, uint32_t max, const char *s)
{
    uint32_t n = length(to);
    while (*s && n + 1u < max) {
        to[n++] = *s++;
    }
    to[n] = 0;
}

JIM_COLD static void append_number(char *to, uint32_t max, char letter, uint32_t v)
{
    char s[12];
    uint32_t n = 0;
    if (letter) {
        s[n++] = letter;
    }
    char digits[10];
    uint32_t k = 0;
    do {
        digits[k++] = (char)('0' + v % 10u);
        v /= 10u;
    } while (v);
    while (k) {
        s[n++] = digits[--k];
    }
    s[n] = 0;
    append(to, max, s);
}

/* ---- names ---- */

JIM_COLD int jim_disk_metadata(const char *name)
{
    static const char *const names[] = { ".DS_Store", ".fseventsd", ".Spotlight-V100", ".Trashes", ".TemporaryItems",
                                         ".apdisk", ".VolumeIcon.icns", ".metadata_never_index",
                                         ".com.apple.timemachine.donotpresent", "System Volume Information",
                                         "$RECYCLE.BIN" };
    if (name[0] == '.' && name[1] == '_') {
        return 1;
    }
    for (uint32_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        if (same(name, names[i])) {
            return 1;
        }
    }
    return 0;
}

/* Never shown: TE-BOOT's files, the filesystem's temporary files and disk mode's own (".jimos*"), metadata. */
JIM_COLD static int hidden(const char *name, int at_root)
{
    return (at_root && jim_fs_protected(name)) || starts(name, ".jimos") || jim_disk_metadata(name);
}

/* UTF-8 to UTF-16 (a long name's), at most `max` units: units written. A bad byte becomes '_'. */
JIM_COLD static uint32_t utf16(const char *s, uint16_t *out, uint32_t max)
{
    uint32_t n = 0;
    const uint8_t *p = (const uint8_t *)s;
    while (*p && n < max) {
        uint32_t c = *p++, more = 0;
        if (c >= 0xF0u && c < 0xF8u) {
            c &= 7u, more = 3;
        } else if (c >= 0xE0u) {
            c &= 15u, more = 2;
        } else if (c >= 0xC0u) {
            c &= 31u, more = 1;
        } else if (c >= 0x80u) {
            c = '_';
        }
        for (; more; more--) {
            if ((*p & 0xC0u) != 0x80u) {
                c = '_';
                break;
            }
            c = c << 6 | (*p++ & 0x3Fu);
        }
        if (c >= 0x10000u) {
            if (n + 2u > max) {
                break;
            }
            c -= 0x10000u;
            out[n++] = (uint16_t)(0xD800u | c >> 10);
            out[n++] = (uint16_t)(0xDC00u | (c & 0x3FFu));
        } else {
            out[n++] = (uint16_t)c;
        }
    }
    return n;
}

/* UTF-16 to UTF-8: bytes written (with the 0), 0 if it doesn't fit. */
JIM_COLD static uint32_t utf8(const uint16_t *in, uint32_t n, char *out, uint32_t max)
{
    uint32_t o = 0;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t c = in[i];
        if (c >= 0xD800u && c < 0xDC00u && i + 1u < n && in[i + 1] >= 0xDC00u && in[i + 1] < 0xE000u) {
            c = 0x10000u + ((c - 0xD800u) << 10 | (in[++i] - 0xDC00u));
        }
        const uint32_t need = c < 0x80u ? 1u : c < 0x800u ? 2u : c < 0x10000u ? 3u : 4u;
        if (o + need + 1u > max) {
            return 0;
        }
        if (need == 1u) {
            out[o++] = (char)c;
        } else if (need == 2u) {
            out[o++] = (char)(0xC0u | c >> 6);
            out[o++] = (char)(0x80u | (c & 0x3Fu));
        } else if (need == 3u) {
            out[o++] = (char)(0xE0u | c >> 12);
            out[o++] = (char)(0x80u | (c >> 6 & 0x3Fu));
            out[o++] = (char)(0x80u | (c & 0x3Fu));
        } else {
            out[o++] = (char)(0xF0u | c >> 18);
            out[o++] = (char)(0x80u | (c >> 12 & 0x3Fu));
            out[o++] = (char)(0x80u | (c >> 6 & 0x3Fu));
            out[o++] = (char)(0x80u | (c & 0x3Fu));
        }
    }
    out[o++] = 0;
    return o;
}

JIM_COLD static uint8_t sfn_checksum(const char sfn[11])
{
    uint8_t sum = 0;
    for (int i = 0; i < 11; i++) {
        sum = (uint8_t)(((sum & 1u) << 7) + (sum >> 1) + (uint8_t)sfn[i]);
    }
    return sum;
}

JIM_COLD static int sfn_char(uint8_t c)
{
    if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) {
        return 1;
    }
    for (const char *p = "!#$%&'()-@^_`{}~"; *p; p++) {
        if ((uint8_t)*p == c) {
            return 1;
        }
    }
    return 0;
}

/* A short name for `shown` with tail ~n (the specification's numeric-tail basis name, simplified). */
JIM_COLD static void make_sfn(const char *shown, uint32_t n, char out[11])
{
    fill(out, ' ', 11);
    const uint32_t len = length(shown);
    uint32_t dot = len;
    for (uint32_t i = len; i > 1u; i--) {
        if (shown[i - 1u] == '.') {
            dot = i - 1u;
            break;
        }
    }
    char tail[8];
    uint32_t t = 0;
    char digits[8];
    uint32_t k = 0;
    do {
        digits[k++] = (char)('0' + n % 10u);
        n /= 10u;
    } while (n && k < 7u);
    tail[t++] = '~';
    while (k) {
        tail[t++] = digits[--k];
    }
    uint32_t b = 0;
    for (uint32_t i = 0; i < dot && b + t < 8u; i++) {
        const uint8_t c = upper((uint8_t)shown[i]);
        if (sfn_char(c)) {
            out[b++] = (char)c;
        }
    }
    if (b == 0) {
        out[b++] = '_';
    }
    for (uint32_t i = 0; i < t; i++) {
        out[b++] = tail[i];
    }
    uint32_t e = 8;
    for (uint32_t i = dot + 1u; i < len && e < 11u; i++) {
        const uint8_t c = upper((uint8_t)shown[i]);
        if (sfn_char(c)) {
            out[e++] = (char)c;
        }
    }
}

/* ---- the snapshot ---- */

JIM_COLD static uint32_t pool_add(jim_disk *d, const char *s)
{
    const uint32_t n = length(s) + 1u;
    if (d->names_used + n > JIM_DISK_NAMES) {
        return 0xFFFFFFFFu;
    }
    const uint32_t at = d->names_used;
    copy(d->names + at, s, n);
    d->names_used += n;
    return at;
}

/* Object i's path in the filesystem into `out`: 0, or -1 (too long). */
JIM_COLD static int object_path(const jim_disk *d, uint32_t i, char *out)
{
    uint32_t chain[64], n = 0;
    for (uint32_t at = i; at && n < 64u; at = d->objects[at].parent) {
        chain[n++] = at;
    }
    out[0] = 0;
    while (n) {
        const char *name = d->names + d->objects[chain[--n]].name;
        if (length(out) + length(name) + 2u > JIM_DISK_PATH) {
            return -1;
        }
        append(out, JIM_DISK_PATH, name);
        if (n) {
            append(out, JIM_DISK_PATH, "/");
        }
    }
    return 0;
}

/* Its name on the disk: the characters a long name can't hold as '_', and a name another has (FAT ignores case) made
 * unique. */
JIM_COLD static int show_name(jim_disk *d, uint32_t i, const char *name)
{
    char shown[JIM_YAFFS_NAME_MAX + 16u];
    uint32_t n = 0;
    for (const char *p = name; *p && n < JIM_YAFFS_NAME_MAX; p++) {
        const uint8_t c = (uint8_t)*p;
        int bad = c < 0x20u;
        for (const char *q = "\\/:*?\"<>|"; *q; q++) {
            bad |= c == (uint8_t)*q;
        }
        shown[n++] = bad ? '_' : (char)c;
    }
    while (n && (shown[n - 1u] == '.' || shown[n - 1u] == ' ')) {
        shown[n - 1u] = '_'; /* a name can't end in a dot or a space */
        break;
    }
    shown[n] = 0;
    char ext[JIM_YAFFS_NAME_MAX + 1u]; /* "name (2).ext" */
    uint32_t dot = n;
    for (uint32_t k = n; k > 1u; k--) {
        if (shown[k - 1u] == '.') {
            dot = k - 1u;
            break;
        }
    }
    copy(ext, shown + dot, n - dot + 1u);
    const jim_disk_object *o = &d->objects[i];
    const jim_disk_object *dir = &d->objects[o->parent];
    for (uint32_t tries = 1;; tries++) {
        int clash = 0;
        for (uint32_t s = dir->child; s < i && !clash; s++) {
            const char *a = d->names + d->objects[s].shown, *b = shown;
            while (*a && upper((uint8_t)*a) == upper((uint8_t)*b)) {
                a++, b++;
            }
            clash = !*a && !*b;
        }
        if (!clash || tries > 99u) {
            break;
        }
        shown[dot < JIM_YAFFS_NAME_MAX - 8u ? dot : JIM_YAFFS_NAME_MAX - 8u] = 0;
        append(shown, sizeof shown, " (");
        append_number(shown, sizeof shown, '\0', tries + 1u);
        append(shown, sizeof shown, ")");
        append(shown, sizeof shown, ext);
    }
    const uint32_t at = pool_add(d, shown);
    if (at == 0xFFFFFFFFu) {
        return -1;
    }
    d->objects[i].shown = at;
    uint16_t units[260];
    const uint32_t u = utf16(shown, units, 255);
    d->objects[i].longs = (uint8_t)((u + 12u) / 13u);
    d->objects[i].slots = d->objects[i].longs + 1u;
    for (uint32_t t = 1;; t++) { /* a short name no sibling before it has */
        make_sfn(shown, t, d->objects[i].sfn);
        int clash = 0;
        for (uint32_t s = dir->child; s < i && !clash; s++) {
            const char *a = d->objects[s].sfn, *b = d->objects[i].sfn;
            int k = 0;
            while (k < 11 && a[k] == b[k]) {
                k++;
            }
            clash = k == 11;
        }
        if (!clash) {
            break;
        }
    }
    return 0;
}

/* One object more under q: 0, or -1 (no room). */
JIM_COLD static int add_object(jim_disk *d, uint32_t q, const char *name, int is_dir, uint32_t bytes, int virtual_)
{
    if (d->count >= JIM_DISK_OBJECTS) {
        return -1;
    }
    jim_disk_object *o = &d->objects[d->count];
    fill(o, 0, sizeof *o);
    o->parent = q;
    o->dir = (uint8_t)is_dir;
    o->size = is_dir ? 0u : bytes;
    o->virt = (uint8_t)virtual_;
    o->name = pool_add(d, name);
    if (o->name == 0xFFFFFFFFu || show_name(d, d->count, name)) {
        return -1;
    }
    d->count++;
    d->objects[q].children++;
    return 0;
}

JIM_COLD static int snapshot(jim_disk *d)
{
    d->count = 1;
    d->names_used = 0;
    jim_disk_object *root = &d->objects[0];
    fill(root, 0, sizeof *root);
    root->dir = 1;
    root->name = root->shown = pool_add(d, "");
    char name[JIM_YAFFS_NAME_MAX + 1u];
    for (uint32_t q = 0; q < d->count; q++) {
        if (!d->objects[q].dir) {
            continue;
        }
        if (object_path(d, q, d->path)) {
            return -1;
        }
        d->objects[q].child = d->count;
        uint32_t bytes;
        int is_dir;
        if (d->objects[q].virt) { /* the computer's metadata folder: only what macOS reads in it */
            if (add_object(d, q, "no_log", 0, 0, 1)) { /* .fseventsd/no_log: no file-system event log */
                return -1;
            }
            continue;
        }
        for (uint32_t k = 0; jim_fs_list(d->fs, d->path, k, name, sizeof name, &bytes, &is_dir) == 0; k++) {
            if (!hidden(name, q == 0) && add_object(d, q, name, is_dir, bytes, 0)) {
                return -1;
            }
        }
        /* At the top, what keeps macOS from filling the disk with its own: no Spotlight index (E159: 20 MB of it in
         * the spool in a minute, and its indexer held the eject up), no event log. Never on the NAND: shown only. */
        if (q == 0 && (add_object(d, 0, ".metadata_never_index", 0, 0, 1) || add_object(d, 0, ".fseventsd", 1, 0, 1))) {
            return -1;
        }
    }
    return 0;
}

/* ---- the volume's layout ---- */

typedef struct {
    uint32_t sectors, spc, fat_sectors, root_sectors, data_start, clusters;
} geometry;

/* The FAT16 geometry for `total` bytes and a root of `root_entries`: a cluster size giving a FAT16 count (16 KB on the
 * unit's 500 MB), the volume grown if it is too small for FAT16 at one sector a cluster. */
JIM_COLD static geometry layout(uint32_t total, uint32_t root_entries)
{
    geometry g;
    g.root_sectors = root_entries * 32u / SECTOR;
    g.sectors = total / SECTOR;
    for (g.spc = 32u;; g.spc /= 2u) {
        for (int pass = 0; pass < 2; pass++) {
            const uint32_t guess = pass ? g.clusters : g.sectors / g.spc;
            g.fat_sectors = ((guess + 2u) * 2u + SECTOR - 1u) / SECTOR;
            g.data_start = 1u + 2u * g.fat_sectors + g.root_sectors;
            g.clusters = g.sectors > g.data_start ? (g.sectors - g.data_start) / g.spc : 0u;
        }
        if (g.clusters >= FAT16_MIN || g.spc == 1u) {
            break;
        }
    }
    while (g.clusters > FAT16_MAX && g.spc < 64u) {
        g.spc *= 2u;
        g.fat_sectors = ((g.sectors / g.spc + 2u) * 2u + SECTOR - 1u) / SECTOR;
        g.data_start = 1u + 2u * g.fat_sectors + g.root_sectors;
        g.clusters = (g.sectors - g.data_start) / g.spc;
    }
    if (g.clusters > FAT16_MAX) {
        g.clusters = FAT16_MAX;
    }
    if (g.clusters < FAT16_MIN + 16u) { /* a small drive (the tests'): grown to a FAT16's least */
        g.clusters = FAT16_MIN + 16u;
        g.fat_sectors = ((g.clusters + 2u) * 2u + SECTOR - 1u) / SECTOR;
        g.data_start = 1u + 2u * g.fat_sectors + g.root_sectors;
    }
    g.sectors = g.data_start + g.clusters * g.spc;
    return g;
}

JIM_COLD static uint32_t root_entries_for(uint32_t slots)
{
    uint32_t n = slots + 1u + 128u; /* the label, and room to add */
    n = (n + 15u) & ~15u;
    return n < 512u ? 512u : n;
}

JIM_COLD uint32_t jim_disk_memory(uint32_t total)
{
    const geometry g = layout(total, 4096u), most = layout(total, 512u); /* the most meta; the most clusters */
    uint32_t bytes = g.data_start * SECTOR;                  /* meta */
    bytes += (most.clusters + 2u) * 4u;                       /* map */
    bytes += JIM_DISK_OBJECTS * sizeof(jim_disk_object);      /* objects */
    bytes += JIM_DISK_OBJECTS * 2u;                           /* owners */
    bytes += JIM_DISK_NAMES;                                  /* names */
    bytes += JIM_DISK_SEGMENT + 64u * SECTOR;                 /* segment, cluster (the largest) */
    bytes += JIM_DISK_OBJECTS * (sizeof(jim_disk_entry) + 4u); /* entries, order */
    return bytes + 64u * 8u;                                  /* alignment */
}

JIM_COLD static void *carve(uint8_t **at, uint32_t *left, uint32_t bytes)
{
    const uint32_t pad = (uint32_t)(-(uintptr_t)*at & 7u);
    if (*left < bytes + pad) {
        return 0;
    }
    void *p = *at + pad;
    *at += bytes + pad;
    *left -= bytes + pad;
    return p;
}

/* The `j`th 32-byte entry of object i's (its long name's parts, last first, then its short name). */
JIM_COLD static void child_entry(const jim_disk *d, uint32_t i, uint32_t j, uint8_t *e)
{
    const jim_disk_object *o = &d->objects[i];
    fill(e, 0, 32);
    if (j < o->longs) {
        uint16_t units[260];
        const uint32_t u = utf16(d->names + o->shown, units, 255);
        const uint32_t part = o->longs - j; /* 1-based */
        e[0] = (uint8_t)(part | (j == 0 ? 0x40u : 0u));
        e[11] = ATTR_LONG;
        e[13] = sfn_checksum(o->sfn);
        static const uint8_t at[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
        for (uint32_t k = 0; k < 13u; k++) {
            const uint32_t c = (part - 1u) * 13u + k;
            put16(e + at[k], c < u ? units[c] : c == u ? 0x0000u : 0xFFFFu);
        }
        return;
    }
    copy(e, o->sfn, 11);
    e[11] = o->dir ? ATTR_DIR : ATTR_ARCHIVE;
    put16(e + 16, DATE);
    put16(e + 18, DATE);
    put16(e + 24, DATE);
    put16(e + 26, o->clusters ? o->first : 0u);
    put32(e + 28, o->dir ? 0u : o->size);
}

/* Directory i's entries from slot `from` (32 bytes each) for `n` slots into `out`. */
JIM_COLD static void dir_entries(const jim_disk *d, uint32_t i, uint32_t from, uint32_t n, uint8_t *out)
{
    fill(out, 0, n * 32u);
    const jim_disk_object *dir = &d->objects[i];
    uint32_t slot = 0;
    if (i == 0) { /* the label */
        if (from == 0 && n) {
            copy(out, "JIMOS      ", 11);
            out[11] = ATTR_LABEL;
            put16(out + 24, DATE);
        }
        slot = 1;
    } else {
        for (uint32_t k = 0; k < 2u; k++, slot++) {
            if (slot >= from && slot < from + n) {
                uint8_t *e = out + (slot - from) * 32u;
                copy(e, k ? "..         " : ".          ", 11);
                e[11] = ATTR_DIR;
                put16(e + 24, DATE);
                const jim_disk_object *to = k ? &d->objects[dir->parent] : dir;
                put16(e + 26, (k && dir->parent == 0) ? 0u : to->first);
            }
        }
    }
    for (uint32_t c = dir->child; c < dir->child + dir->children && slot < from + n; c++) {
        const uint32_t s = d->objects[c].slots;
        if (slot + s > from) {
            for (uint32_t j = 0; j < s; j++) {
                if (slot + j >= from && slot + j < from + n) {
                    child_entry(d, c, j, out + (slot + j - from) * 32u);
                }
            }
        }
        slot += s;
    }
}

JIM_COLD static void boot_sector(jim_disk *d, uint8_t *b)
{
    fill(b, 0, SECTOR);
    b[0] = 0xEB, b[1] = 0x3C, b[2] = 0x90;
    copy(b + 3, "JIMOS   ", 8);
    put16(b + 11, SECTOR);
    b[13] = (uint8_t)d->spc;
    put16(b + 14, d->reserved);
    b[16] = 2;
    put16(b + 17, d->root_entries);
    put16(b + 19, d->sectors < 65536u ? d->sectors : 0u);
    b[21] = 0xF8;
    put16(b + 22, d->fat_sectors);
    put16(b + 24, 63);
    put16(b + 26, 255);
    put32(b + 28, 0);
    put32(b + 32, d->sectors < 65536u ? 0u : d->sectors);
    b[36] = 0x80;
    b[38] = 0x29;
    put32(b + 39, 0x4A494D4Fu ^ d->sectors); /* the volume's serial */
    copy(b + 43, "JIMOS      ", 11);
    copy(b + 54, "FAT16   ", 8);
    b[510] = 0x55, b[511] = 0xAA;
}

JIM_COLD static void set_fat(jim_disk *d, uint32_t c, uint32_t v)
{
    for (uint32_t f = 0; f < 2u; f++) {
        put16(d->meta + (d->reserved + f * d->fat_sectors) * SECTOR + c * 2u, v);
    }
}

JIM_COLD int jim_disk_begin(jim_disk *d, jim_fs *fs, void *mem, uint32_t mem_bytes)
{
    fill(d, 0, sizeof *d);
    d->fs = fs;
    if (fs->state != JIM_FS_READY) {
        return -1;
    }
    uint32_t total, free_bytes, bad, reserve;
    jim_fs_space(fs, &total, &free_bytes, &bad, &reserve);
    geometry g = layout(total, 4096u); /* the most memory it can need: the biggest root's meta, the smallest's clusters */
    const geometry most = layout(total, 512u);
    uint8_t *at = mem;
    uint32_t left = mem_bytes;
    d->meta = carve(&at, &left, g.data_start * SECTOR);
    d->map = carve(&at, &left, (most.clusters + 2u) * 4u);
    d->objects = carve(&at, &left, JIM_DISK_OBJECTS * sizeof(jim_disk_object));
    d->owners = carve(&at, &left, JIM_DISK_OBJECTS * 2u);
    d->names = carve(&at, &left, JIM_DISK_NAMES);
    d->segment = carve(&at, &left, JIM_DISK_SEGMENT);
    d->cluster = carve(&at, &left, 64u * SECTOR);
    d->entries = carve(&at, &left, JIM_DISK_OBJECTS * sizeof(jim_disk_entry));
    d->order = carve(&at, &left, JIM_DISK_OBJECTS * 4u);
    if (!d->meta || !d->map || !d->objects || !d->owners || !d->names || !d->segment || !d->cluster || !d->entries ||
        !d->order || snapshot(d)) {
        return -1;
    }
    uint32_t root_slots = 0;
    for (uint32_t c = 0; c < d->objects[0].children; c++) {
        root_slots += d->objects[d->objects[0].child + c].slots;
    }
    if (root_slots + 1u > 4096u) {
        return -1;
    }
    d->root_entries = root_entries_for(root_slots);
    g = layout(total, d->root_entries);
    d->sectors = g.sectors, d->spc = g.spc, d->fat_sectors = g.fat_sectors, d->root_sectors = g.root_sectors;
    d->data_start = g.data_start, d->clusters = g.clusters, d->reserved = 1;
    d->cluster_bytes = d->spc * SECTOR;
    /* clusters: each directory's, each file's, in the snapshot's order */
    uint32_t next = 2;
    d->owners_n = 0;
    for (uint32_t i = 1; i < d->count; i++) {
        jim_disk_object *o = &d->objects[i];
        uint32_t bytes = o->size;
        if (o->dir) {
            uint32_t slots = 2;
            for (uint32_t c = 0; c < o->children; c++) {
                slots += d->objects[o->child + c].slots;
            }
            bytes = slots * 32u;
        }
        o->clusters = (bytes + d->cluster_bytes - 1u) / d->cluster_bytes;
        o->first = o->clusters ? next : 0u;
        next += o->clusters;
        if (o->clusters) {
            d->owners[d->owners_n++] = (uint16_t)i;
        }
        if (next > d->clusters + 2u) {
            return -1; /* (more than the drive: can't be) */
        }
    }
    d->used_clusters = next - 2u;
    /* the room the computer gets: the NAND's free room, the reserve and a margin kept, halved (spool, then copy) */
    const uint32_t keep = reserve + MARGIN;
    const uint32_t room = free_bytes > keep ? (free_bytes - keep) / 2u : 0u;
    d->free_clusters = room / d->cluster_bytes;
    if (d->free_clusters > d->clusters - d->used_clusters) {
        d->free_clusters = d->clusters - d->used_clusters;
    }
    d->per_segment = JIM_DISK_SEGMENT / d->cluster_bytes;
    d->slots_max = room / d->cluster_bytes + d->per_segment; /* (the open segment's rewrites cost nothing) */
    d->stats.room_bytes = d->free_clusters * d->cluster_bytes;
    /* the memory part */
    fill(d->meta, 0, d->data_start * SECTOR);
    fill(d->map, 0, (d->clusters + 2u) * 4u);
    boot_sector(d, d->meta);
    set_fat(d, 0, 0xFFF8u);
    set_fat(d, 1, 0xFFFFu);
    for (uint32_t i = 1; i < d->count; i++) {
        const jim_disk_object *o = &d->objects[i];
        for (uint32_t k = 0; k < o->clusters; k++) {
            set_fat(d, o->first + k, k + 1u < o->clusters ? o->first + k + 1u : END);
        }
    }
    for (uint32_t c = next + d->free_clusters; c < d->clusters + 2u; c++) {
        set_fat(d, c, BAD); /* past the room: never used */
    }
    dir_entries(d, 0, 0, d->root_entries, d->meta + (d->reserved + 2u * d->fat_sectors) * SECTOR);
    d->state = JIM_DISK_ON;
    return 0;
}

uint32_t jim_disk_sectors(const jim_disk *d)
{
    return d->sectors;
}

/* ---- reading ---- */

JIM_COLD static void segment_path(char *out, uint32_t segment)
{
    out[0] = 0;
    append(out, JIM_DISK_PATH, SPOOL_DIR "/");
    append_number(out, JIM_DISK_PATH, 's', segment);
}

/* The object holding cluster c, or 0. */
JIM_COLD static uint32_t owner(const jim_disk *d, uint32_t c)
{
    uint32_t lo = 0, hi = d->owners_n;
    while (lo < hi) {
        const uint32_t mid = (lo + hi) / 2u;
        const jim_disk_object *o = &d->objects[d->owners[mid]];
        if (c < o->first) {
            hi = mid;
        } else if (c >= o->first + o->clusters) {
            lo = mid + 1u;
        } else {
            return d->owners[mid];
        }
    }
    return 0;
}

/* `n` bytes of cluster c from `off` (multiples of 32): 0, or -1. */
JIM_COLD static int read_cluster(jim_disk *d, uint32_t c, uint32_t off, uint32_t n, uint8_t *out)
{
    if (c < 2u || c >= d->clusters + 2u) {
        fill(out, 0, n);
        return 0;
    }
    if (d->map[c]) {
        const uint32_t slot = d->map[c] - 1u, seg = slot / d->per_segment;
        const uint32_t at = (slot % d->per_segment) * d->cluster_bytes + off;
        if (seg == d->open) {
            copy(out, d->segment + at, n);
            return 0;
        }
        segment_path(d->path2, seg);
        return jim_fs_read(d->fs, d->path2, at, out, n) == (int32_t)n ? 0 : -1;
    }
    const uint32_t i = owner(d, c);
    if (!i) {
        fill(out, 0, n);
        return 0;
    }
    const jim_disk_object *o = &d->objects[i];
    if (o->dir) {
        dir_entries(d, i, ((c - o->first) * d->cluster_bytes + off) / 32u, n / 32u, out);
        return 0;
    }
    if (object_path(d, i, d->path2)) {
        return -1;
    }
    const int32_t got = jim_fs_read(d->fs, d->path2, (c - o->first) * d->cluster_bytes + off, out, n);
    if (got < 0) {
        return -1;
    }
    fill(out + got, 0, n - (uint32_t)got);
    return 0;
}

JIM_COLD int jim_disk_read(jim_disk *d, uint32_t lba, uint32_t count, uint8_t *out)
{
    while (count) {
        if (lba >= d->sectors) {
            return -1;
        }
        if (lba < d->data_start) {
            copy(out, d->meta + lba * SECTOR, SECTOR);
            lba++, count--, out += SECTOR;
            continue;
        }
        const uint32_t rel = lba - d->data_start, c = 2u + rel / d->spc, s = rel % d->spc;
        const uint32_t n = d->spc - s < count ? d->spc - s : count;
        if (read_cluster(d, c, s * SECTOR, n * SECTOR, out)) {
            return -1;
        }
        lba += n, count -= n, out += n * SECTOR;
        d->stats.read_bytes += n * SECTOR;
    }
    return 0;
}

/* ---- writing ---- */

/* The open segment written as a file: 0, 1 busy (the queue full: tick it), -1 no room. */
JIM_COLD static int flush(jim_disk *d)
{
    if (!d->fill) {
        return 0;
    }
    segment_path(d->path2, d->open);
    if (jim_fs_write(d->fs, d->path2, 0, 0, d->segment, d->fill * d->cluster_bytes)) {
        return jim_fs_idle(d->fs) ? -1 : 1;
    }
    d->stats.spool_bytes += d->fill * d->cluster_bytes;
    d->open++;
    d->fill = 0;
    return 0;
}

JIM_COLD int32_t jim_disk_write(jim_disk *d, uint32_t lba, uint32_t count, const uint8_t *in)
{
    if (d->state != JIM_DISK_ON) {
        return -1;
    }
    uint32_t done = 0;
    while (done < count) {
        if (lba >= d->sectors) {
            return -1;
        }
        if (lba < d->data_start) {
            copy(d->meta + lba * SECTOR, in, SECTOR);
            lba++, done++, in += SECTOR;
            continue;
        }
        const uint32_t rel = lba - d->data_start, c = 2u + rel / d->spc, s = rel % d->spc;
        const uint32_t n = d->spc - s < count - done ? d->spc - s : count - done;
        if (c >= d->clusters + 2u) {
            return -1;
        }
        uint32_t slot = d->map[c] ? d->map[c] - 1u : 0xFFFFFFFFu;
        if (slot == 0xFFFFFFFFu || slot / d->per_segment != d->open) { /* a new slot in the open segment */
            if (d->fill == d->per_segment) {
                const int r = flush(d);
                if (r) {
                    return r > 0 ? (int32_t)done : -1;
                }
            }
            if (d->slots >= d->slots_max) {
                return -1;
            }
            const uint32_t fresh = d->open * d->per_segment + d->fill;
            uint8_t *to = d->segment + d->fill * d->cluster_bytes;
            if (n < d->spc && read_cluster(d, c, 0, d->cluster_bytes, to)) { /* a part: the rest as it was */
                return -1;
            }
            d->fill++;
            d->slots++;
            d->map[c] = fresh + 1u;
            slot = fresh;
        }
        copy(d->segment + (slot % d->per_segment) * d->cluster_bytes + s * SECTOR, in, n * SECTOR);
        lba += n, done += n, in += n * SECTOR;
        d->stats.written_bytes += n * SECTOR;
    }
    return (int32_t)done;
}

/* ---- the commit ---- */

static uint32_t fat_next(const jim_disk *d, uint32_t c)
{
    return get16(d->meta + d->reserved * SECTOR + c * 2u);
}

static int chain_ok(const jim_disk *d, uint32_t c)
{
    return c >= 2u && c < d->clusters + 2u;
}

/* Entry e's path on the volume (the names it was given; a kept object's own name where the computer didn't rename it). */
JIM_COLD static int entry_path(const jim_disk *d, uint32_t e, char *out)
{
    uint32_t chain[64], n = 0;
    for (uint32_t at = e; at && n < 64u; at = d->entries[at].parent) {
        chain[n++] = at;
    }
    if (n == 64u) {
        return -1;
    }
    out[0] = 0;
    while (n) {
        const char *name = d->names + d->entries[chain[--n]].name;
        if (length(out) + length(name) + 2u > JIM_DISK_PATH) {
            return -1;
        }
        append(out, JIM_DISK_PATH, name);
        if (n) {
            append(out, JIM_DISK_PATH, "/");
        }
    }
    return 0;
}

/* One directory's entries (entries[q]'s), appended: 0, or -1 (too many). */
JIM_COLD static int parse_dir(jim_disk *d, uint32_t q)
{
    uint16_t units[260];
    uint32_t longs = 0, sum = 0, expect = 0;
    int have_long = 0;
    uint32_t c = d->entries[q].first, steps = 0;
    const int root = q == 0;
    uint32_t slots = root ? d->root_entries : d->cluster_bytes / 32u;
    for (;;) {
        const uint8_t *base;
        if (root) {
            base = d->meta + (d->reserved + 2u * d->fat_sectors) * SECTOR;
        } else {
            if (!chain_ok(d, c) || ++steps > d->clusters || read_cluster(d, c, 0, d->cluster_bytes, d->cluster)) {
                return 0;
            }
            base = d->cluster;
        }
        for (uint32_t k = 0; k < slots; k++) {
            const uint8_t *e = base + k * 32u;
            if (e[0] == 0) {
                return 0;
            }
            if (e[0] == 0xE5u) {
                have_long = 0;
                continue;
            }
            if ((e[11] & 0x3Fu) == ATTR_LONG) {
                const uint32_t ord = e[0] & 0x3Fu;
                if (e[0] & 0x40u) {
                    longs = ord;
                    expect = ord;
                    sum = e[13];
                    have_long = ord >= 1u && ord <= 20u;
                    for (uint32_t i = 0; i < 260u; i++) {
                        units[i] = 0;
                    }
                }
                if (!have_long || ord != expect || e[13] != sum) {
                    have_long = 0;
                    continue;
                }
                static const uint8_t at[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
                for (uint32_t i = 0; i < 13u; i++) {
                    units[(ord - 1u) * 13u + i] = (uint16_t)get16(e + at[i]);
                }
                expect--;
                continue;
            }
            if (e[11] & ATTR_LABEL) {
                have_long = 0;
                continue;
            }
            if (e[0] == '.' && (e[1] == ' ' || e[1] == '.')) {
                have_long = 0;
                continue;
            }
            char name[JIM_YAFFS_NAME_MAX * 3u + 4u];
            name[0] = 0;
            if (have_long && expect == 0 && sfn_checksum((const char *)e) == sum) {
                uint32_t u = 0;
                while (u < longs * 13u && units[u] != 0 && units[u] != 0xFFFFu) {
                    u++;
                }
                if (!utf8(units, u, name, sizeof name)) {
                    name[0] = 0;
                }
            }
            have_long = 0;
            if (!name[0]) { /* a short name only: its case from the NT byte (0x08 the name, 0x10 the extension lower) */
                uint32_t n = 0;
                for (uint32_t i = 0; i < 8u && e[i] != ' '; i++) {
                    uint8_t ch = i == 0 && e[0] == 0x05u ? 0xE5u : e[i];
                    name[n++] = (char)((e[12] & 0x08u) && ch >= 'A' && ch <= 'Z' ? ch + 32 : ch);
                }
                if (e[8] != ' ') {
                    name[n++] = '.';
                    for (uint32_t i = 8; i < 11u && e[i] != ' '; i++) {
                        name[n++] = (char)((e[12] & 0x10u) && e[i] >= 'A' && e[i] <= 'Z' ? e[i] + 32 : e[i]);
                    }
                }
                name[n] = 0;
            }
            if (jim_disk_metadata(name) || starts(name, ".jimos") || (root && jim_fs_protected(name))) {
                continue; /* the computer's metadata, and names that are never the computer's: never kept */
            }
            if (d->entries_n >= JIM_DISK_OBJECTS) {
                return -1;
            }
            jim_disk_entry *x = &d->entries[d->entries_n];
            fill(x, 0, sizeof *x);
            x->parent = q;
            x->dir = (e[11] & ATTR_DIR) != 0;
            x->first = get16(e + 26);
            x->size = x->dir ? 0u : get32(e + 28);
            x->match = -1;
            const uint32_t at_name = pool_add(d, name);
            if (at_name == 0xFFFFFFFFu) {
                return -1;
            }
            x->name = at_name;
            d->entries_n++;
        }
        if (root) {
            return 0;
        }
        c = fat_next(d, c);
    }
}

/* Is file entry e object i, untouched: its clusters i's, none rewritten, its size i's? */
JIM_COLD static int untouched(const jim_disk *d, const jim_disk_entry *e, const jim_disk_object *o)
{
    if (o->dir || e->size != o->size) {
        return 0;
    }
    if (!o->clusters) {
        return e->first == 0;
    }
    uint32_t c = e->first;
    for (uint32_t k = 0; k < o->clusters; k++) {
        if (c != o->first + k || d->map[c]) {
            return 0;
        }
        c = fat_next(d, c);
    }
    return 1;
}

/* Which entries are the snapshot's objects; a matched object's own name back where the computer showed it unchanged
 * (a name with characters FAT can't hold, or made unique). */
JIM_COLD static void match(jim_disk *d)
{
    for (uint32_t e = 1; e < d->entries_n; e++) {
        jim_disk_entry *x = &d->entries[e];
        const uint32_t i = x->first ? owner(d, x->first) : 0u;
        const jim_disk_object *o = &d->objects[i];
        if (i && o->first == x->first && o->dir == x->dir && (x->dir || untouched(d, x, o))) {
            x->match = (int32_t)i;
        }
    }
    for (uint32_t e = 1; e < d->entries_n; e++) { /* a file shown twice (cross-linked): kept once, written the other */
        jim_disk_entry *x = &d->entries[e];
        for (uint32_t f = e + 1u; x->match >= 0 && !x->dir && f < d->entries_n; f++) {
            if (d->entries[f].match == x->match) {
                d->entries[f].match = -1;
            }
        }
    }
    for (uint32_t e = 1; e < d->entries_n; e++) { /* zero-byte files have no cluster: the same one where it was */
        jim_disk_entry *x = &d->entries[e];
        if (x->match < 0 && !x->dir && x->size == 0 && x->first == 0) {
            const jim_disk_entry *p = &d->entries[x->parent];
            const int32_t dir = x->parent == 0 ? 0 : p->match;
            if (dir >= 0) {
                const jim_disk_object *pd = &d->objects[dir];
                for (uint32_t c = pd->child; c < pd->child + pd->children; c++) {
                    const jim_disk_object *o = &d->objects[c];
                    if (!o->dir && !o->clusters && same(d->names + o->shown, d->names + x->name)) {
                        x->match = (int32_t)c;
                    }
                }
            }
        }
    }
    for (uint32_t e = 1; e < d->entries_n; e++) {
        jim_disk_entry *x = &d->entries[e];
        if (x->match >= 0 && same(d->names + x->name, d->names + d->objects[x->match].shown)) {
            x->name = d->objects[x->match].name; /* its own name back */
        }
    }
}

/* 1 if the new tree has a file (dir: a directory) at path `p` (order[]: the entries' path hashes). */
JIM_COLD static int in_tree(jim_disk *d, const char *p, int dir)
{
    const uint32_t h = hash(p);
    for (uint32_t e = 1; e < d->entries_n; e++) {
        const jim_disk_entry *x = &d->entries[e];
        if (x->dir == dir && x->state != E_SKIP && d->order[e] == h && !entry_path(d, e, d->path2) &&
            same(d->path2, p)) {
            return 1;
        }
    }
    return 0;
}

JIM_COLD static void stage_path(char *out, char letter, uint32_t n)
{
    out[0] = 0;
    append(out, JIM_DISK_PATH, STAGE_DIR "/");
    append_number(out, JIM_DISK_PATH, letter, n);
}

/* A step of streaming entry `at` into the staging folder: 1 more (or busy), 0 this file done. */
JIM_COLD static int stage_step(jim_disk *d)
{
    jim_disk_entry *x = &d->entries[d->at];
    jim_fs *fs = d->fs;
    if (d->sub == 0) { /* begin */
        stage_path(d->path, 'n', d->at);
        if (x->size == 0) {
            if (jim_fs_write(fs, d->path, 0, 0, 0, 0)) {
                if (!jim_fs_idle(fs)) {
                    return 1;
                }
                x->state = E_FAILED;
                d->stats.errors++;
            } else {
                x->state = E_STAGED;
            }
            return 0;
        }
        if (jim_fs_stream_begin(fs, d->path, 0)) {
            if (!jim_fs_idle(fs)) {
                return 1;
            }
            x->state = E_FAILED;
            d->stats.errors++;
            return 0;
        }
        d->sub = 1;
        d->chain = x->first;
        d->left = x->size;
        d->pos = d->len = 0;
        return 1;
    }
    if (d->sub == 1) {
        if (d->pos == d->len) { /* the next cluster */
            if (!d->left) {
                d->sub = 2;
                return 1;
            }
            if (!chain_ok(d, d->chain) || read_cluster(d, d->chain, 0, d->cluster_bytes, d->cluster)) {
                jim_fs_stream_abort(fs); /* a broken chain or an unreadable page: not written */
                x->state = E_FAILED;
                d->stats.errors++;
                return 0;
            }
            d->len = d->left < d->cluster_bytes ? d->left : d->cluster_bytes;
            d->pos = 0;
            d->left -= d->len;
            d->chain = fat_next(d, d->chain);
        }
        const int32_t took = jim_fs_stream(fs, d->cluster + d->pos, d->len - d->pos);
        if (took < 0) {
            if (!jim_fs_idle(fs)) {
                return 1;
            }
            jim_fs_stream_abort(fs);
            x->state = E_FAILED;
            d->stats.errors++;
            return 0;
        }
        d->pos += (uint32_t)took;
        return 1;
    }
    const int r = jim_fs_stream_end(fs, 0);
    if (r > 0) {
        return 1;
    }
    x->state = r == 0 ? E_STAGED : E_FAILED;
    d->stats.errors += r != 0;
    return 0;
}

/* Waits for the filesystem's queue: 1 still busy, 0 idle (the phase moves on). */
JIM_COLD static int wait_idle(jim_disk *d, uint32_t next)
{
    if (!jim_fs_idle(d->fs)) {
        return 1;
    }
    d->phase = next;
    d->at = 0;
    d->sub = 0;
    return 1;
}

/* A rename the queue can't take now (busy: 1) or ever (counted as an error: 0 moved on). */
JIM_COLD static int retry(jim_disk *d, int r)
{
    if (r == 0) {
        return 0;
    }
    if (!jim_fs_idle(d->fs)) {
        return 1;
    }
    d->stats.errors++;
    return 0;
}

JIM_COLD int jim_disk_commit_step(jim_disk *d)
{
    uint32_t *hashes = d->order;
    if (d->state == JIM_DISK_ON) {
        d->state = JIM_DISK_COMMITTING;
        d->phase = P_FLUSH;
    }
    if (d->state != JIM_DISK_COMMITTING) {
        return d->state == JIM_DISK_DONE ? 0 : -1;
    }
    jim_fs *fs = d->fs;
    d->stats.phase = d->phase;
    switch (d->phase) {
    case P_FLUSH: {
        const int r = flush(d);
        if (r > 0) {
            return 1;
        }
        if (r < 0) {
            d->stats.errors++;
        }
        d->open = 0xFFFFFFFFu; /* every slot read from its file from here */
        d->phase = P_FLUSH_WAIT;
        return 1;
    }
    case P_FLUSH_WAIT:
        if (wait_idle(d, P_PARSE) && d->phase == P_PARSE) {
            d->entries_n = 1;
            fill(&d->entries[0], 0, sizeof d->entries[0]);
            d->entries[0].dir = 1;
            d->entries[0].name = d->objects[0].name;
        }
        return 1;
    case P_PARSE:
        if (d->at < d->entries_n) {
            if (d->entries[d->at].dir && (d->at == 0 || d->entries[d->at].first) && parse_dir(d, d->at)) {
                d->stats.errors++;
            }
            d->at++;
            return 1;
        }
        d->phase = P_MATCH;
        return 1;
    case P_MATCH:
        match(d);
        d->stats.todo = 0;
        for (uint32_t e = 1; e < d->entries_n; e++) {
            jim_disk_entry *x = &d->entries[e];
            x->state = E_NEW;
            if (x->parent && d->entries[x->parent].state == E_SKIP) {
                x->state = E_SKIP; /* in a folder that can't be had */
            }
            hashes[e] = entry_path(d, e, d->path) ? 0u : hash(d->path);
            if (hashes[e] == 0u) {
                x->state = E_SKIP;
                d->stats.errors++;
            }
            d->stats.todo += !x->dir && x->match < 0 && x->state != E_SKIP;
        }
        for (uint32_t e = 1; e < d->entries_n; e++) {
            const jim_disk_entry *x = &d->entries[e];
            if (!x->dir && x->match >= 0 && x->state != E_SKIP) {
                d->objects[x->match].kept = 1;
            }
        }
        d->phase = P_STAGE;
        d->at = 1;
        d->sub = 0;
        return 1;
    case P_STAGE:
        while (d->at < d->entries_n &&
               (d->entries[d->at].dir || d->entries[d->at].match >= 0 || d->entries[d->at].state == E_SKIP)) {
            d->at++;
        }
        if (d->at >= d->entries_n) {
            d->phase = P_STAGE_WAIT;
            return 1;
        }
        if (stage_step(d) == 0) {
            d->stats.done++;
            d->at++;
            d->sub = 0;
        }
        return 1;
    case P_STAGE_WAIT:
        return wait_idle(d, P_AWAY);
    case P_AWAY: /* kept files whose place changed: into the staging folder first (a swap can't collide) */
        for (; d->at < d->entries_n; d->at++) {
            const jim_disk_entry *x = &d->entries[d->at];
            if (x->dir || x->match < 0 || x->state == E_SKIP) {
                continue;
            }
            if (object_path(d, (uint32_t)x->match, d->path) || entry_path(d, d->at, d->path2)) {
                continue;
            }
            if (same(d->path, d->path2)) {
                continue;
            }
            stage_path(d->path2, 'm', (uint32_t)x->match);
            if (retry(d, jim_fs_rename(fs, d->path, d->path2))) {
                return 1;
            }
        }
        d->phase = P_AWAY_WAIT;
        return 1;
    case P_AWAY_WAIT:
        return wait_idle(d, P_REMOVE);
    case P_REMOVE: /* the snapshot's files not kept, but where a new file takes their place (it replaces them) */
        for (; d->at < d->count; d->at++) {
            const jim_disk_object *o = &d->objects[d->at];
            if (o->dir || !d->at || o->virt) {
                continue;
            }
            if (o->kept || object_path(d, d->at, d->path) || in_tree(d, d->path, 0)) {
                continue;
            }
            const int r = jim_fs_remove(fs, d->path);
            if (r && !jim_fs_idle(fs)) {
                return 1;
            }
            d->stats.removed += r == 0;
        }
        d->phase = P_RMDIR;
        d->at = d->count;
        return 1;
    case P_RMDIR: /* the snapshot's directories gone, the deepest first (the snapshot is breadth first) */
        for (; d->at > 1u; d->at--) {
            const uint32_t i = d->at - 1u;
            if (!d->objects[i].dir || d->objects[i].virt || object_path(d, i, d->path) || in_tree(d, d->path, 1)) {
                continue;
            }
            const int r = jim_fs_remove(fs, d->path); /* (not empty: something hidden in it; left) */
            if (r && !jim_fs_idle(fs)) {
                return 1;
            }
            d->stats.removed += r == 0;
        }
        d->phase = P_REMOVE_WAIT;
        return 1;
    case P_REMOVE_WAIT:
        return wait_idle(d, P_MKDIR);
    case P_MKDIR:
        for (; d->at < d->entries_n; d->at++) {
            const jim_disk_entry *x = &d->entries[d->at];
            if (!x->dir || x->state == E_SKIP || entry_path(d, d->at, d->path)) {
                continue;
            }
            const int r = jim_fs_mkdir(fs, d->path);
            if (r && !jim_fs_idle(fs)) {
                return 1;
            }
            d->stats.made += r == 0 && x->match < 0;
            d->stats.errors += r != 0; /* (a file there it couldn't remove) */
        }
        d->phase = P_PLACE;
        d->at = 1;
        return 1;
    case P_PLACE:
        for (; d->at < d->entries_n; d->at++) {
            const jim_disk_entry *x = &d->entries[d->at];
            if (x->dir || x->state == E_SKIP || x->state == E_FAILED || entry_path(d, d->at, d->path2)) {
                continue;
            }
            if (x->match >= 0) {
                if (object_path(d, (uint32_t)x->match, d->path) || same(d->path, d->path2)) {
                    d->stats.kept++;
                    continue;
                }
                stage_path(d->path, 'm', (uint32_t)x->match);
            } else {
                stage_path(d->path, 'n', d->at);
            }
            const int r = jim_fs_rename(fs, d->path, d->path2);
            if (retry(d, r)) {
                return 1;
            }
            if (r == 0) {
                if (x->match >= 0) {
                    d->stats.renamed++;
                } else {
                    d->stats.written++;
                }
            }
        }
        d->phase = P_PLACE_WAIT;
        return 1;
    case P_PLACE_WAIT:
        return wait_idle(d, P_CLEAN);
    case P_CLEAN: { /* what is left in the staging folder (what failed), the spool's segments */
        char name[JIM_YAFFS_NAME_MAX + 1u];
        uint32_t bytes;
        int is_dir;
        for (int pass = 0; pass < 2; pass++) {
            const char *dir = pass ? SPOOL_DIR : STAGE_DIR;
            for (uint32_t k = d->sub; jim_fs_list(fs, dir, k, name, sizeof name, &bytes, &is_dir) == 0; k++) {
                if (is_dir) {
                    continue;
                }
                d->path[0] = 0;
                append(d->path, JIM_DISK_PATH, dir);
                append(d->path, JIM_DISK_PATH, "/");
                append(d->path, JIM_DISK_PATH, name);
                if (jim_fs_remove(fs, d->path)) {
                    if (jim_fs_idle(fs)) {
                        d->sub = k + 1u; /* can't be removed: past it */
                        d->stats.errors++;
                    }
                }
                return 1;
            }
            d->sub = 0;
        }
        d->phase = P_CLEAN_DIRS;
        return 1;
    }
    case P_CLEAN_DIRS:
        (void)jim_fs_remove(fs, STAGE_DIR);
        d->phase = P_CLEAN_WAIT;
        d->sub = 0;
        return 1;
    case P_CLEAN_WAIT:
        if (!jim_fs_idle(fs)) {
            return 1;
        }
        if (d->sub == 0) {
            (void)jim_fs_remove(fs, SPOOL_DIR);
            d->sub = 1;
            return 1;
        }
        d->phase = P_DONE;
        d->state = JIM_DISK_DONE;
        d->stats.phase = P_DONE;
        return 0;
    default:
        d->state = JIM_DISK_FAILED;
        return -1;
    }
}
