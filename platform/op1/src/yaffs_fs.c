/* JimOS's filesystem on the NAND (yaffs_fs.h, ADR 0011). Portable C: no hardware, the flash through callbacks. Main
 * loop only (JIM_COLD: in SDRAM through the instruction cache on the unit). */
#include "yaffs_fs.h"

#include "jim/module.h"

#define PAGE JIM_YAFFS_PAGE
#define SPARE JIM_YAFFS_SPARE
#define PAGES JIM_YAFFS_PAGES
#define FIRST JIM_YAFFS_FIRST_BLOCK
#define BLOCKS JIM_YAFFS_BLOCKS
#define DATA_PAGES 63u      /* page 63: the summary */
#define HEADROOM 2u         /* free blocks above the reserve only garbage collection may take */
#define ID_HASH 8192u
#define NAME_HASH 4096u
#define NAMES_BYTES (96u << 10)
#define STEP_BUDGET 2400u   /* bytes a mount step reads (about a page, ~3.5 ms on the unit, E120) */
#define READ_COST 32u       /* a read command's own cost, in bytes */
#define DMA_COST_SHIFT 2u   /* a byte read by the NFC's page mode costs about a quarter of one by the core (E136: 7.8 MB/s against 2.2 on the unit) */
#define GC_SPARES 16u       /* spare reads a pass counts as one NAND operation */
#define FIRST_ID 0x101u
#define MAX_ID 0x3FFFFu     /* the tags carry 18 bits of parent */
#define MAX_CHUNK 0x10000u  /* 128 MB a file */
#define LIVE_STEP 1024u     /* map entries a mount step counts (E135) */
#define NO_NAME 0xFFFFFFFFu
#define NO_OBJECT 0xFFFFFFFFu
#define TEMP_PREFIX ".jimos."
#define TEMP_SUFFIX ".tmp"

enum { B_FREE = 1, B_ERASED, B_USED, B_CKPT, B_BAD, B_RETIRE };
#define B_STATE 0x0Fu
#define B_SUMMARY 0x10u
#define B_PINNED 0x20u

#define O_USED 0x01u
#define O_VISIBLE 0x02u
#define O_LIVE 0x04u      /* its newest header on the chip says it exists */
#define O_PENDING 0x08u   /* a queued write isn't done */
#define O_TEMP 0x10u      /* on the chip under its temporary name */
#define O_PROTECTED 0x20u /* TE-BOOT's: /OP1_vdk.ldr, /samsung.dat */
#define O_KNOWN 0x40u     /* its newest header has been read (mounting) */
#define O_GROW 0x80u      /* its map grows as chunks come (a stream; data seen before its header) */

enum { OP_WRITE = 1, OP_REMOVE, OP_MKDIR, OP_SOPEN, OP_SPAGE, OP_SCLOSE, OP_RENAME };
enum { OPS_QUEUED, OPS_STARTED, OPS_DONE, OPS_CANCELLED, OPS_FILLING }; /* FILLING: its bytes still coming (E306) */
enum { M_CLEAR, M_CLASSIFY, M_SORT, M_SCAN, M_NAMES, M_RESOLVE, M_LIVE };
enum { SC_START, SC_GAPS, SC_TAGS, SC_TAKE };
enum { G_TAGS, G_GAPS, G_MOVE, G_ERASE };

static const char *const protected_names[2] = { "OP1_vdk.ldr", "samsung.dat" };

/* ---- small helpers ---- */

/* E149: by words whenever both sides share an alignment (the head by bytes first): in SDRAM with the data cache off
 * every read stalls the core, so a byte at a time cost a 64 KB read 41 ms on the unit. */
JIM_COLD static void copy(void *to, const void *from, uint32_t n)
{
    uint8_t *t = to;
    const uint8_t *f = from;
    if ((((uintptr_t)t ^ (uintptr_t)f) & 3u) == 0) {
        for (; n && ((uintptr_t)t & 3u); n--) {
            *t++ = *f++;
        }
        for (; n >= 16u; n -= 16u, t += 16, f += 16) {
            const uint32_t a = ((const uint32_t *)(const void *)f)[0], b = ((const uint32_t *)(const void *)f)[1],
                           c = ((const uint32_t *)(const void *)f)[2], d = ((const uint32_t *)(const void *)f)[3];
            ((uint32_t *)(void *)t)[0] = a;
            ((uint32_t *)(void *)t)[1] = b;
            ((uint32_t *)(void *)t)[2] = c;
            ((uint32_t *)(void *)t)[3] = d;
        }
        for (; n >= 4u; n -= 4u, t += 4, f += 4) {
            *(uint32_t *)(void *)t = *(const uint32_t *)(const void *)f;
        }
    }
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

/* 0 equal; else byte order */
JIM_COLD static int compare(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return (int)(uint8_t)*a - (int)(uint8_t)*b;
}

/* `a` (n bytes, not terminated) equals the string b */
JIM_COLD static int same_n(const char *a, uint32_t n, const char *b)
{
    for (uint32_t i = 0; i < n; i++) {
        if (a[i] != b[i]) {
            return 0;
        }
    }
    return b[n] == 0;
}

static uint32_t chunks_of(uint32_t bytes)
{
    return (bytes + PAGE - 1u) / PAGE;
}

static uint32_t block_state(const jim_fs *fs, uint32_t b)
{
    return fs->blocks[b].state & B_STATE;
}

JIM_COLD static void set_state(jim_fs *fs, uint32_t b, uint32_t state)
{
    jim_fs_block *k = &fs->blocks[b];
    const uint32_t old = k->state & B_STATE;
    jim_fs_stats *s = &fs->stats;
    s->blocks_free -= old == B_FREE || old == B_ERASED;
    s->blocks_used -= old == B_USED || old == B_RETIRE;
    s->blocks_bad -= old == B_BAD;
    s->blocks_checkpoint -= old == B_CKPT;
    s->blocks_free += state == B_FREE || state == B_ERASED;
    s->blocks_used += state == B_USED || state == B_RETIRE;
    s->blocks_bad += state == B_BAD;
    s->blocks_checkpoint += state == B_CKPT;
    k->state = (uint8_t)((k->state & ~B_STATE) | state);
    fs->space_ok = 0;
}

/* A block's dead pages, as jim_fs_stats_of counts them. */
static uint32_t dead_of(const jim_fs_block *k)
{
    if ((k->state & B_STATE) != B_USED && (k->state & B_STATE) != B_RETIRE) {
        return 0;
    }
    const uint32_t usable = k->used > DATA_PAGES ? DATA_PAGES : k->used;
    return usable > k->live ? usable - k->live : 0u;
}

/* E391: the two changes every page written makes (a page live, the block's pages written one more) keep the dead
 * pages' count right as they go, where each used to drop it: the count read every block's record again, 0.56 ms on
 * the unit, once a page while recording. `before`: dead_of(k) before the change. Any other change still drops it. */
static void space_step(jim_fs *fs, const jim_fs_block *k, uint32_t before)
{
    if (fs->space_ok) {
        fs->space_dead += dead_of(k) - before;
    }
}

JIM_COLD static void live_add(jim_fs *fs, uint32_t addr, int delta)
{
    const uint32_t b = addr >> 6;
    if (addr && b >= FIRST && b < BLOCKS) {
        jim_fs_block *k = &fs->blocks[b];
        const uint32_t before = dead_of(k);
        k->live = (uint16_t)(delta < 0 && k->live == 0 ? 0 : (int)k->live + delta);
        space_step(fs, k, before);
    }
}

/* ---- objects: the id hash (linear probing, deletion by backward shift) ---- */

static uint32_t id_home(uint32_t id)
{
    return (id * 2654435761u) >> 19 & (ID_HASH - 1u);
}

JIM_COLD static jim_fs_object *find(const jim_fs *fs, uint32_t id)
{
    for (uint32_t s = id_home(id), n = 0; n < ID_HASH; s = (s + 1u) & (ID_HASH - 1u), n++) {
        const uint32_t i = fs->id_hash[s];
        if (i == 0) {
            return 0;
        }
        if (fs->objects[i - 1u].id == id) {
            return &fs->objects[i - 1u];
        }
    }
    return 0;
}

JIM_COLD static uint16_t slot_of(const jim_fs *fs, const jim_fs_object *o)
{
    return (uint16_t)(o - fs->objects);
}

JIM_COLD static jim_fs_object *add_object(jim_fs *fs, uint32_t id)
{
    uint32_t s = fs->free_slot;
    for (uint32_t n = 0; n < JIM_FS_OBJECTS && fs->objects[s].flags; n++) {
        s = (s + 1u) % JIM_FS_OBJECTS;
    }
    if (fs->objects[s].flags || fs->stats.objects * 8u >= ID_HASH * 7u) {
        return 0;
    }
    fs->free_slot = (s + 1u) % JIM_FS_OBJECTS;
    jim_fs_object *o = &fs->objects[s];
    *o = (jim_fs_object){ 0 };
    o->id = id;
    o->flags = O_USED;
    o->name = NO_NAME;
    uint32_t h = id_home(id);
    while (fs->id_hash[h]) {
        h = (h + 1u) & (ID_HASH - 1u);
    }
    fs->id_hash[h] = (uint16_t)(s + 1u);
    fs->stats.objects++;
    return o;
}

JIM_COLD static void map_free(jim_fs *fs, jim_fs_object *o);

/* An object out of the index (not visible, nothing of it left on the chip or queued). */
JIM_COLD static void drop_object(jim_fs *fs, jim_fs_object *o)
{
    const uint32_t mask = ID_HASH - 1u, slot = slot_of(fs, o) + 1u;
    uint32_t j = id_home(o->id);
    while (fs->id_hash[j] != slot) {
        j = (j + 1u) & mask;
    }
    fs->id_hash[j] = 0;
    for (uint32_t k = (j + 1u) & mask; fs->id_hash[k]; k = (k + 1u) & mask) {
        const uint32_t h = id_home(fs->objects[fs->id_hash[k] - 1u].id);
        const int in_range = j < k ? (h > j && h <= k) : (h > j || h <= k);
        if (!in_range) {
            fs->id_hash[j] = fs->id_hash[k];
            fs->id_hash[k] = 0;
            j = k;
        }
    }
    map_free(fs, o);
    if (o->name != NO_NAME) {
        fs->names_garbage += length(fs->names + o->name) + 1u;
    }
    *o = (jim_fs_object){ 0 };
    fs->stats.objects--;
}

/* ---- names ---- */

JIM_COLD static const char *name_of(const jim_fs *fs, const jim_fs_object *o)
{
    return o->name == NO_NAME ? "" : fs->names + o->name;
}

/* Shell sort of `n` slots (in fs->order) by `key`. */
JIM_COLD static void sort_slots(jim_fs *fs, uint32_t n, uint32_t (*key)(const jim_fs_object *))
{
    uint16_t *a = fs->order;
    for (uint32_t gap = n / 2u; gap; gap /= 2u) {
        for (uint32_t i = gap; i < n; i++) {
            const uint16_t v = a[i];
            const uint32_t kv = key(&fs->objects[v]);
            uint32_t j = i;
            for (; j >= gap && key(&fs->objects[a[j - gap]]) > kv; j -= gap) {
                a[j] = a[j - gap];
            }
            a[j] = v;
        }
    }
}

static uint32_t name_key(const jim_fs_object *o)
{
    return o->name;
}

static uint32_t map_key(const jim_fs_object *o)
{
    return o->map;
}

JIM_COLD static void compact_names(jim_fs *fs)
{
    uint32_t n = 0;
    for (uint32_t s = 0; s < JIM_FS_OBJECTS; s++) {
        if (fs->objects[s].flags && fs->objects[s].name != NO_NAME) {
            fs->order[n++] = (uint16_t)s;
        }
    }
    sort_slots(fs, n, name_key);
    uint32_t to = 0;
    for (uint32_t i = 0; i < n; i++) {
        jim_fs_object *o = &fs->objects[fs->order[i]];
        const uint32_t len = length(fs->names + o->name) + 1u;
        for (uint32_t k = 0; k < len; k++) {
            fs->names[to + k] = fs->names[o->name + k];
        }
        o->name = to;
        to += len;
    }
    fs->names_used = to;
    fs->names_garbage = 0;
}

/* `name` (n bytes) as o's name: 0, or -1 (no room). */
JIM_COLD static int set_name(jim_fs *fs, jim_fs_object *o, const char *name, uint32_t n)
{
    if (fs->names_used + n + 1u > fs->names_max && fs->names_garbage) {
        compact_names(fs);
    }
    if (fs->names_used + n + 1u > fs->names_max) {
        return -1;
    }
    if (o->name != NO_NAME) {
        fs->names_garbage += length(fs->names + o->name) + 1u;
    }
    o->name = fs->names_used;
    for (uint32_t i = 0; i < n; i++) {
        fs->names[fs->names_used++] = name[i];
    }
    fs->names[fs->names_used++] = 0;
    return 0;
}

/* ---- the name hash: visible objects by parent and name ---- */

JIM_COLD static uint32_t name_home(uint32_t parent, const char *name, uint32_t n)
{
    uint32_t h = 0x811C9DC5u ^ parent;
    for (uint32_t i = 0; i < n; i++) {
        h = (h ^ (uint8_t)name[i]) * 0x01000193u;
    }
    return h & (NAME_HASH - 1u);
}

JIM_COLD static jim_fs_object *lookup_in(const jim_fs *fs, uint32_t parent, const char *name, uint32_t n)
{
    for (uint32_t i = fs->name_hash[name_home(parent, name, n)]; i;) {
        const jim_fs_object *o = &fs->objects[i - 1u];
        if (o->parent == parent && same_n(name, n, name_of(fs, o))) {
            return (jim_fs_object *)o;
        }
        i = o->next;
    }
    return 0;
}

JIM_COLD static void show(jim_fs *fs, jim_fs_object *o)
{
    const char *name = name_of(fs, o);
    const uint32_t h = name_home(o->parent, name, length(name));
    o->next = fs->name_hash[h];
    fs->name_hash[h] = (uint16_t)(slot_of(fs, o) + 1u);
    o->flags |= O_VISIBLE;
    fs->gen++;
}

JIM_COLD static void hide(jim_fs *fs, jim_fs_object *o)
{
    if (!(o->flags & O_VISIBLE)) {
        return;
    }
    const char *name = name_of(fs, o);
    uint16_t *link = &fs->name_hash[name_home(o->parent, name, length(name))];
    const uint16_t me = (uint16_t)(slot_of(fs, o) + 1u);
    while (*link && *link != me) {
        link = &fs->objects[*link - 1u].next;
    }
    if (*link) {
        *link = o->next;
    }
    o->next = 0;
    o->flags &= (uint8_t)~O_VISIBLE;
    fs->gen++;
}

/* ---- chunk maps: 3 bytes a chunk (its page: block << 6 | page), in one pool ---- */

JIM_COLD static uint32_t map_get(const jim_fs *fs, const jim_fs_object *o, uint32_t chunk)
{
    if (chunk == 0 || chunk > o->map_n) {
        return 0;
    }
    const uint8_t *p = fs->pool + 3u * (o->map + chunk - 1u);
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16;
}

JIM_COLD static void map_set(jim_fs *fs, jim_fs_object *o, uint32_t chunk, uint32_t addr)
{
    uint8_t *p = fs->pool + 3u * (o->map + chunk - 1u);
    p[0] = (uint8_t)addr;
    p[1] = (uint8_t)(addr >> 8);
    p[2] = (uint8_t)(addr >> 16);
}

JIM_COLD static void compact_maps(jim_fs *fs)
{
    uint32_t n = 0;
    for (uint32_t s = 0; s < JIM_FS_OBJECTS; s++) {
        if (fs->objects[s].flags && fs->objects[s].map_n) {
            fs->order[n++] = (uint16_t)s;
        }
    }
    sort_slots(fs, n, map_key);
    uint32_t to = 0;
    for (uint32_t i = 0; i < n; i++) {
        jim_fs_object *o = &fs->objects[fs->order[i]];
        if (o->map != to) {
            for (uint32_t k = 0; k < 3u * o->map_n; k++) {
                fs->pool[3u * to + k] = fs->pool[3u * o->map + k];
            }
            o->map = to;
        }
        to += o->map_n;
    }
    fs->pool_used = to;
    fs->pool_garbage = 0;
}

JIM_COLD static void map_free(jim_fs *fs, jim_fs_object *o)
{
    if (o->map_n) {
        if (o->map + o->map_n == fs->pool_used) {
            fs->pool_used = o->map;
        } else {
            fs->pool_garbage += o->map_n;
        }
    }
    o->map = 0;
    o->map_n = 0;
}

/* o's map at least `need` entries (new ones zero): 0, or -1 (no room). */
JIM_COLD static int map_grow(jim_fs *fs, jim_fs_object *o, uint32_t need)
{
    if (need <= o->map_n) {
        return 0;
    }
    if (o->map_n && o->map + o->map_n == fs->pool_used && o->map + need <= fs->pool_max) {
        fill(fs->pool + 3u * (o->map + o->map_n), 0, 3u * (need - o->map_n)); /* the last map: grown in place */
        fs->pool_used = o->map + need;
        o->map_n = need;
        return 0;
    }
    uint32_t want = (o->flags & O_GROW) && 2u * o->map_n > need ? 2u * o->map_n : need;
    want = (o->flags & O_GROW) && want < 32u ? 32u : want;
    if (fs->pool_used + want > fs->pool_max && fs->pool_garbage) {
        compact_maps(fs);
    }
    if (fs->pool_used + want > fs->pool_max) {
        want = need;
    }
    if (fs->pool_used + want > fs->pool_max) {
        return -1;
    }
    const uint32_t at = fs->pool_used;
    copy(fs->pool + 3u * at, fs->pool + 3u * o->map, 3u * o->map_n);
    fill(fs->pool + 3u * (at + o->map_n), 0, 3u * (want - o->map_n));
    fs->pool_used += want;
    fs->pool_garbage += o->map_n;
    o->map = at;
    o->map_n = want;
    return 0;
}

/* o's map cut to `n` entries, the pages beyond no longer live. */
JIM_COLD static void map_trim(jim_fs *fs, jim_fs_object *o, uint32_t n, int count_live)
{
    if (n >= o->map_n) {
        return;
    }
    for (uint32_t c = n + 1u; count_live && c <= o->map_n; c++) {
        live_add(fs, map_get(fs, o, c), -1);
    }
    if (o->map + o->map_n == fs->pool_used) {
        fs->pool_used = o->map + n;
    } else {
        fs->pool_garbage += o->map_n - n;
    }
    o->map_n = n;
    if (!n) {
        o->map = 0;
    }
}

/* ---- reading ---- */

JIM_COLD static int rd(jim_fs *fs, uint32_t b, uint32_t p, uint32_t column, uint8_t *out, uint32_t n)
{
    fs->budget += n + READ_COST;
    fs->stats.reads++;
    if (fs->state == JIM_FS_MOUNTING) {
        fs->stats.mount_reads++;
        fs->stats.mount_bytes += n;
    }
    return fs->flash.read(fs->flash.ctx, b, p, column, out, n);
}

/* Parts first..first + count - 1 (256 bytes each) of page `p` of block `b` into `out`, with each part's Hamming ECC as
 * read into ecc[2k], ecc[2k + 1] (the NFC's own when the flash reads by its page mode, E136; else computed here), then
 * `spare_n` spare bytes into `spare` (the parts reaching the data's end). 0, or -1. */
JIM_COLD static int rd_parts(jim_fs *fs, uint32_t b, uint32_t p, uint32_t first, uint32_t count, uint8_t *out,
                             uint16_t *ecc, uint8_t *spare, uint32_t spare_n)
{
    const uint32_t n = 256u * count;
    fs->stats.reads++;
    if (fs->state == JIM_FS_MOUNTING) {
        fs->stats.mount_reads++;
        fs->stats.mount_bytes += n + spare_n;
    }
    if (fs->flash.read_parts) {
        const int r = fs->flash.read_parts(fs->flash.ctx, b, p, first, count, out, ecc, spare, spare_n);
        fs->budget += (r > 0 ? n >> DMA_COST_SHIFT : n) + spare_n + READ_COST;
        return r < 0 ? -1 : 0;
    }
    fs->budget += n + spare_n + READ_COST;
    if (fs->flash.read(fs->flash.ctx, b, p, 256u * first, out, n) ||
        (spare_n && fs->flash.read(fs->flash.ctx, b, p, PAGE, spare, spare_n))) {
        return -1;
    }
    for (uint32_t k = 0; k < count; k++) {
        jim_yaffs_hamming(out + 256u * k, &ecc[2u * k], &ecc[2u * k + 1u]);
    }
    return 0;
}

/* The cache's parts lo..hi, just read with their ECC (ecc[0] for part lo), checked against the spare's: 0, or -1. */
JIM_COLD static int cache_check(jim_fs *fs, uint32_t lo, uint32_t hi, const uint16_t *ecc)
{
    for (uint32_t k = lo; k <= hi; k++) {
        const int r = jim_yaffs_correct_part_ecc(fs->cache + 256u * k, fs->cache + PAGE, k, ecc + 2u * (k - lo));
        if (r < 0) {
            fs->stats.ecc_failed++;
            return -1;
        }
        fs->stats.ecc_fixed += (uint32_t)r;
        fs->cache_parts |= 1u << k;
    }
    return 0;
}

/* Page `addr`'s parts lo..hi (256 bytes each) into the cache, checked by their ECC; its tags too. 0, or -1. One read
 * for the parts missing in a row; parts up to the data's end come with the spare in one read. */
JIM_COLD static int cache_load(jim_fs *fs, uint32_t addr, uint32_t lo, uint32_t hi)
{
    uint8_t *spare = fs->cache + PAGE;
    const uint32_t b = addr >> 6, p = addr & 63u;
    uint16_t ecc[16];
    if (fs->cache_addr != addr) {
        fs->cache_addr = 0;
        const int to_end = hi == PAGE / 256u - 1u;
        if ((to_end ? rd_parts(fs, b, p, lo, hi - lo + 1u, fs->cache + 256u * lo, ecc, spare, SPARE)
                    : rd(fs, b, p, PAGE, spare, SPARE)) ||
            jim_yaffs_tags_of(spare, &fs->cache_tags)) {
            return -1;
        }
        fs->cache_addr = addr;
        fs->cache_parts = 0;
        if (to_end) {
            return cache_check(fs, lo, hi, ecc);
        }
    }
    for (uint32_t k = lo; k <= hi;) {
        if (fs->cache_parts >> k & 1u) {
            k++;
            continue;
        }
        uint32_t e = k;
        while (e < hi && !(fs->cache_parts >> (e + 1u) & 1u)) {
            e++;
        }
        if (rd_parts(fs, b, p, k, e - k + 1u, fs->cache + 256u * k, ecc, 0, 0) || cache_check(fs, k, e, ecc)) {
            return -1;
        }
        k = e + 1u;
    }
    return 0;
}

/* ---- the queue's memory: a ring, allocated and released in order ---- */

JIM_COLD static int ring_alloc(jim_fs *fs, uint32_t n, uint32_t *at)
{
    *at = 0;
    if (!n) {
        return 0;
    }
    if (!fs->ring_live) {
        fs->ring_head = fs->ring_tail = 0;
    }
    if (fs->ring_tail >= fs->ring_head) {
        if (fs->ring_tail + n <= fs->ring_size) {
            *at = fs->ring_tail;
        } else if (n < fs->ring_head) {
            *at = 0;
        } else {
            return -1;
        }
    } else if (fs->ring_tail + n < fs->ring_head) {
        *at = fs->ring_tail;
    } else {
        return -1;
    }
    fs->ring_tail = *at + n;
    fs->ring_live++;
    return 0;
}

JIM_COLD static jim_fs_op *op_at(jim_fs *fs, uint32_t i)
{
    return &fs->ops[(fs->op_head + i) % JIM_FS_OPS];
}

JIM_COLD static jim_fs_op *push(jim_fs *fs, uint32_t kind, jim_fs_object *o, uint32_t at, uint32_t bytes,
                                uint32_t pages)
{
    if (fs->op_count >= JIM_FS_OPS) {
        return 0;
    }
    jim_fs_op *op = op_at(fs, fs->op_count++);
    *op = (jim_fs_op){ 0 };
    op->kind = (uint8_t)kind;
    op->obj = slot_of(fs, o);
    op->at = at;
    op->bytes = bytes;
    op->pages = pages;
    fs->stats.queued_pages += pages;
    fs->stats.queued_bytes += bytes;
    fs->stats.queued_ops++;
    return op;
}

JIM_COLD static void op_finish(jim_fs *fs, jim_fs_op *op, uint32_t state)
{
    fs->stats.queued_pages -= op->pages;
    op->pages = 0;
    op->state = (uint8_t)state;
}

JIM_COLD static void release_head(jim_fs *fs)
{
    jim_fs_op *op = op_at(fs, 0);
    if (op->bytes) {
        fs->stats.queued_bytes -= op->bytes;
        fs->ring_live--;
    }
    fs->stats.queued_ops--;
    fs->op_head = (fs->op_head + 1u) % JIM_FS_OPS;
    fs->op_count--;
    fs->ring_head = fs->ring_tail;
    for (uint32_t i = 0; i < fs->op_count; i++) {
        if (op_at(fs, i)->bytes) {
            fs->ring_head = op_at(fs, i)->at;
            break;
        }
    }
    if (!fs->ring_live) {
        fs->ring_head = fs->ring_tail = 0;
    }
}

/* ---- writing pages ---- */

JIM_COLD static int drop_checkpoint_step(jim_fs *fs)
{
    for (uint32_t b = FIRST; b < BLOCKS; b++) {
        if (block_state(fs, b) == B_CKPT && fs->blocks[b].live == 0) {
            fs->stats.erases++;
            if (fs->flash.erase(fs->flash.ctx, b)) {
                (void)fs->flash.mark_bad(fs->flash.ctx, b);
                fs->stats.marked_bad++;
                set_state(fs, b, B_BAD);
            } else {
                set_state(fs, b, B_ERASED);
                fs->blocks[b].sequence = 0;
                fs->blocks[b].used = 0;
                fs->space_ok = 0;
            }
            return 1;
        }
    }
    fs->checkpoint_dropped = 1; /* TE-BOOT's next start scans everything, and writes a new one */
    return 0;
}

/* What is due before a page can be written: TE-BOOT's checkpoint dropped, the full block's summary, a new block
 * erased. 1 one was done (a NAND operation), 0 ready (fs->cur, fs->cur_page), -1 no room. */
JIM_COLD static int ready(jim_fs *fs, int gc)
{
    if (!fs->checkpoint_dropped && drop_checkpoint_step(fs)) {
        return 1;
    }
    if (fs->cur && fs->cur_page == DATA_PAGES) {
        fill(fs->data, 0xFF, PAGE);
        copy(fs->data, fs->summary, JIM_YAFFS_SUMMARY_BYTES);
        const jim_yaffs_tags t = { fs->cur_sequence, JIM_YAFFS_SUMMARY_OBJECT, 1, JIM_YAFFS_SUMMARY_BYTES };
        jim_yaffs_spare(&t, fs->data, fs->spare);
        fs->stats.programs++;
        const uint32_t b = fs->cur;
        fs->cur = 0;
        if (fs->flash.program(fs->flash.ctx, b, DATA_PAGES, fs->data, fs->spare)) {
            set_state(fs, b, B_RETIRE);
        } else {
            fs->blocks[b].used = PAGES;
            fs->blocks[b].state |= B_SUMMARY;
            fs->space_ok = 0;
        }
        return 1;
    }
    if (fs->cur) {
        return 0;
    }
    const uint32_t limit = JIM_YAFFS_RESERVE + (gc ? 0u : HEADROOM);
    if (fs->stats.blocks_free <= limit) {
        return -1;
    }
    uint32_t b = fs->alloc_next < FIRST || fs->alloc_next >= BLOCKS ? FIRST : fs->alloc_next;
    for (uint32_t n = 0; n < BLOCKS - FIRST; n++, b = b + 1u < BLOCKS ? b + 1u : FIRST) {
        const uint32_t st = block_state(fs, b);
        if (st == B_FREE || st == B_ERASED) {
            break;
        }
    }
    fs->alloc_next = b + 1u;
    if (block_state(fs, b) != B_FREE && block_state(fs, b) != B_ERASED) {
        return -1;
    }
    int did = 0;
    if (block_state(fs, b) == B_FREE) { /* a block is erased by JimOS before it writes there, always */
        fs->stats.erases++;
        did = 1;
        if (fs->flash.erase(fs->flash.ctx, b)) {
            (void)fs->flash.mark_bad(fs->flash.ctx, b);
            fs->stats.marked_bad++;
            set_state(fs, b, B_BAD);
            return 1;
        }
    }
    set_state(fs, b, B_USED);
    fs->blocks[b].state &= (uint8_t)~(B_SUMMARY | B_PINNED);
    if (fs->max_sequence < 0x1000u) {
        fs->max_sequence = 0x1000u; /* YAFFS2's lowest; below it 0x21, a checkpoint's */
    }
    fs->blocks[b].sequence = fs->cur_sequence = ++fs->max_sequence;
    fs->blocks[b].used = 0;
    fs->blocks[b].live = 0;
    fs->space_ok = 0;
    fs->cur = b;
    fs->cur_page = 0;
    fill(fs->summary, 0, JIM_YAFFS_SUMMARY_BYTES);
    return did;
}

/* `data` with tags `t` (its sequence set here) as the next page. 2 written (*addr), 1 a NAND operation done but not
 * this page yet (call again next pass), -1 no room. */
JIM_COLD static int put(jim_fs *fs, jim_yaffs_tags *t, const uint8_t *data, int gc, uint32_t *addr)
{
    const int r = ready(fs, gc);
    if (r) {
        return r;
    }
    t->sequence = fs->cur_sequence;
    jim_yaffs_spare(t, data, fs->spare);
    fs->stats.programs++;
    const uint32_t b = fs->cur, p = fs->cur_page;
    if (fs->flash.program(fs->flash.ctx, b, p, data, fs->spare)) {
        set_state(fs, b, B_RETIRE); /* its live pages are moved out, then it's marked bad */
        fs->blocks[b].used = (uint8_t)(p + 1u);
        fs->space_ok = 0;
        fs->cur = 0;
        return 1;
    }
    uint8_t *e = fs->summary + 12u * p;
    jim_yaffs_put32(e, t->object);
    jim_yaffs_put32(e + 4, t->chunk);
    jim_yaffs_put32(e + 8, t->bytes);
    fs->cur_page++;
    {
        const uint32_t before = dead_of(&fs->blocks[b]);
        fs->blocks[b].used = (uint8_t)fs->cur_page;
        space_step(fs, &fs->blocks[b], before);
    }
    *addr = b << 6 | p;
    return 2;
}

/* The header at `addr` is o's newest. */
JIM_COLD static void header_moved(jim_fs *fs, jim_fs_object *o, uint32_t addr)
{
    live_add(fs, o->header, -1);
    o->header = addr;
    o->pages++;
    live_add(fs, addr, 1);
}

JIM_COLD static void temp_name(char out[24], uint32_t id)
{
    static const char hex[] = "0123456789abcdef";
    uint32_t n = 0;
    for (const char *p = TEMP_PREFIX; *p; p++) {
        out[n++] = *p;
    }
    for (int s = 20; s >= 0; s -= 4) {
        out[n++] = hex[id >> s & 15u];
    }
    for (const char *p = TEMP_SUFFIX; *p; p++) {
        out[n++] = *p;
    }
    out[n] = 0;
}

JIM_COLD static int is_temp(const char *name)
{
    const uint32_t n = length(name), a = length(TEMP_PREFIX), z = length(TEMP_SUFFIX);
    return n > a + z && same_n(name, a, TEMP_PREFIX) && same_n(name + n - z, z, TEMP_SUFFIX);
}

/* o's header (its name, or its temporary name), as the next page: put's result. */
JIM_COLD static int put_header(jim_fs *fs, jim_fs_object *o, int temporary, uint32_t size)
{
    char temp[24];
    const char *name = name_of(fs, o);
    if (temporary) {
        temp_name(temp, o->id);
        name = temp;
    }
    jim_yaffs_header(fs->data, o->type, o->parent, name, size, 0);
    jim_yaffs_tags t;
    jim_yaffs_header_tags(&t, 0, o->id, o->type, o->parent, size, 0);
    uint32_t addr;
    const int r = put(fs, &t, fs->data, 0, &addr);
    if (r == 2) {
        header_moved(fs, o, addr);
        o->flags |= O_LIVE;
        o->flags = (uint8_t)(temporary ? o->flags | O_TEMP : o->flags & ~O_TEMP);
    }
    return r;
}

/* x removed as TE's code removes (E121): a header moving it to the deleted directory, named "deleted", size 0,
 * shrinking. Its data is dead then; the header is needed while other pages of it remain. put's result. */
JIM_COLD static int put_removal(jim_fs *fs, jim_fs_object *x)
{
    jim_yaffs_header(fs->data, x->type, JIM_YAFFS_DELETED, "deleted", 0, 1);
    jim_yaffs_tags t;
    jim_yaffs_header_tags(&t, 0, x->id, x->type, JIM_YAFFS_DELETED, 0, 1);
    uint32_t addr;
    const int r = put(fs, &t, fs->data, 0, &addr);
    if (r == 2) {
        live_add(fs, x->header, -1);
        x->header = addr;
        x->pages++;
        if (x->pages > 1u) {
            live_add(fs, addr, 1);
        }
        for (uint32_t c = 1; c <= x->map_n; c++) {
            live_add(fs, map_get(fs, x, c), -1);
        }
        map_free(fs, x);
        x->flags &= (uint8_t)~(O_LIVE | O_TEMP | O_GROW);
        fs->stats.cleanups++;
    }
    return r;
}

/* A file this one replaces: the same name and directory, on the chip, neither shown nor queued. */
JIM_COLD static jim_fs_object *replaced(jim_fs *fs, const jim_fs_object *o)
{
    const char *name = name_of(fs, o);
    for (uint32_t s = 0; s < JIM_FS_OBJECTS; s++) {
        jim_fs_object *x = &fs->objects[s];
        if (x != o && (x->flags & O_LIVE) && !(x->flags & (O_VISIBLE | O_PENDING)) && x->parent == o->parent &&
            x->type == o->type && x->name != NO_NAME && !compare(name_of(fs, x), name)) {
            return x;
        }
    }
    return 0;
}

/* A data chunk from the queue's memory. put's result. */
JIM_COLD static int put_chunk(jim_fs *fs, jim_fs_object *o, uint32_t chunk, const uint8_t *from, uint32_t bytes)
{
    fill(fs->data, 0xFF, PAGE);
    copy(fs->data, from, bytes);
    jim_yaffs_tags t = { 0, o->id, chunk, bytes };
    uint32_t addr;
    if (chunk > o->map_n && map_grow(fs, o, chunk)) {
        return -1;
    }
    const int r = put(fs, &t, fs->data, 0, &addr);
    if (r == 2) {
        live_add(fs, map_get(fs, o, chunk), -1);
        map_set(fs, o, chunk, addr);
        live_add(fs, addr, 1);
        o->pages++;
    }
    return r;
}

/* The head op a step: 1 a NAND operation done, 0 none needed (done, or nothing), -1 blocked (no room). */
JIM_COLD static int op_do(jim_fs *fs, jim_fs_op *op)
{
    jim_fs_object *o = &fs->objects[op->obj];
    op->state = OPS_STARTED;
    int r = 0;
    switch (op->kind) {
    case OP_WRITE: {
        const uint32_t n = chunks_of(o->size);
        if (op->step == 0) {
            r = put_header(fs, o, 1, 0);
        } else if (op->step <= n) {
            const uint32_t at = (op->step - 1u) * PAGE, bytes = o->size - at < PAGE ? o->size - at : PAGE;
            r = put_chunk(fs, o, op->step, fs->ring + op->at + at, bytes);
        } else if (op->step == n + 1u) {
            r = put_header(fs, o, 0, o->size);
        } else {
            jim_fs_object *x = replaced(fs, o);
            if (x) {
                r = put_removal(fs, x);
                return r == 2 ? 1 : r;
            }
            o->flags &= (uint8_t)~O_PENDING;
            o->op = 0;
            op_finish(fs, op, OPS_DONE);
            return 0;
        }
        break;
    }
    case OP_MKDIR:
        r = put_header(fs, o, 0, 0);
        if (r == 2) {
            o->flags &= (uint8_t)~O_PENDING;
            o->op = 0;
            op_finish(fs, op, OPS_DONE);
            return 1;
        }
        return r;
    case OP_REMOVE:
        if (o->flags & O_LIVE) {
            r = put_removal(fs, o);
            if (r != 2) {
                return r;
            }
        }
        op_finish(fs, op, OPS_DONE);
        o->flags &= (uint8_t)~O_PENDING;
        o->op = 0;
        if (!o->pages && !(o->flags & O_VISIBLE)) {
            drop_object(fs, o);
        }
        return r == 2 ? 1 : 0;
    case OP_RENAME: /* its header under its new name and directory, then the file it replaces removed (a cut
                     * between the two: the mount keeps the newer header, resolve()) */
        if (op->step == 0) {
            r = put_header(fs, o, 0, o->type == JIM_YAFFS_FILE ? o->size : 0u);
        } else {
            jim_fs_object *x = replaced(fs, o);
            if (x) {
                r = put_removal(fs, x);
                return r == 2 ? 1 : r;
            }
            o->flags &= (uint8_t)~O_PENDING;
            o->op = 0;
            op_finish(fs, op, OPS_DONE);
            return 0;
        }
        break;
    case OP_SOPEN:
        r = put_header(fs, o, 1, 0);
        if (r == 2) {
            op_finish(fs, op, OPS_DONE);
            return 1;
        }
        return r;
    case OP_SPAGE:
        r = put_chunk(fs, o, op->chunk, fs->ring + op->at, op->bytes);
        if (r == 2) {
            op_finish(fs, op, OPS_DONE);
            return 1;
        }
        return r;
    case OP_SCLOSE:
        if (op->step == 0) {
            o->size = op->chunk;
            map_trim(fs, o, chunks_of(o->size), 1);
            r = put_header(fs, o, 0, o->size);
            if (r == 2) { /* renamed on the chip: shown now, unless a newer write of that name is queued */
                const char *name = name_of(fs, o);
                jim_fs_object *v = lookup_in(fs, o->parent, name, length(name));
                if (!v || !(v->flags & O_PENDING)) {
                    if (v) {
                        hide(fs, v);
                    }
                    show(fs, o);
                }
                o->flags &= (uint8_t)~O_GROW;
            }
        } else {
            jim_fs_object *x = replaced(fs, o);
            if (x && (o->flags & O_VISIBLE)) {
                r = put_removal(fs, x);
                return r == 2 ? 1 : r;
            }
            o->flags &= (uint8_t)~O_PENDING;
            o->op = 0;
            op_finish(fs, op, OPS_DONE);
            return 0;
        }
        break;
    default:
        op_finish(fs, op, OPS_DONE);
        return 0;
    }
    if (r == 2) {
        op->step++;
        return 1;
    }
    return r;
}

JIM_COLD static int queue_step(jim_fs *fs)
{
    while (fs->op_count) {
        jim_fs_op *op = op_at(fs, 0);
        if (op->state == OPS_DONE || op->state == OPS_CANCELLED) {
            release_head(fs);
            continue;
        }
        if (op->state == OPS_FILLING) {
            return 0; /* E306: a file handed over in parts, not all here yet: nothing of it or after it is written */
        }
        const int r = op_do(fs, op);
        if (r) {
            return r;
        }
    }
    return 0;
}

/* ---- garbage collection ---- */

JIM_COLD static uint32_t in_victim(const jim_fs *fs, uint32_t id)
{
    uint32_t n = 0;
    for (uint32_t p = 0; p < PAGES; p++) {
        n += fs->gc_valid[p] && fs->gc_tags[p].object != NO_OBJECT && (fs->gc_tags[p].object & 0x0FFFFFFFu) == id;
    }
    return n;
}

/* 1 if page p of the victim (its tags known) is needed by the index. */
JIM_COLD static int page_live(const jim_fs *fs, uint32_t p)
{
    if (!fs->gc_valid[p]) {
        return 0;
    }
    const jim_yaffs_tags *t = &fs->gc_tags[p];
    const uint32_t addr = fs->gc_block << 6 | p;
    if (t->object == NO_OBJECT || t->object == 0 || (t->object & 0x0FFFFFFFu) <= JIM_YAFFS_SUMMARY_OBJECT) {
        return 0;
    }
    if (t->chunk == 0 || (t->chunk & JIM_YAFFS_HEADER_FLAG)) {
        const uint32_t id = t->object & 0x0FFFFFFFu;
        const jim_fs_object *o = find(fs, id);
        if (!o || o->header != addr) {
            return 0;
        }
        return (o->flags & O_LIVE) || o->pages > in_victim(fs, id);
    }
    const jim_fs_object *o = find(fs, t->object);
    return o && map_get(fs, o, t->chunk) == addr;
}

JIM_COLD static uint32_t gc_pick(jim_fs *fs)
{
    const uint32_t free_blocks = fs->stats.blocks_free;
    const int roomy = free_blocks > JIM_YAFFS_RESERVE + 16u;
    uint32_t best = 0, best_live = 0xFFFFu, best_seq = 0;
    for (uint32_t b = FIRST; b < BLOCKS; b++) {
        const jim_fs_block *k = &fs->blocks[b];
        const uint32_t st = k->state & B_STATE;
        if (b == fs->cur || (k->state & B_PINNED)) {
            continue;
        }
        if (st == B_RETIRE) {
            return b;
        }
        if (st != B_USED) {
            continue;
        }
        const uint32_t live = k->live, usable = k->used > DATA_PAGES ? DATA_PAGES : k->used; /* (not the summary) */
        int want;
        if (fs->gc_urgent || fs->gc_hard) {
            want = live < usable;
        } else {
            want = live == 0 || (live <= 16u && live < usable) || (roomy && !(k->state & B_SUMMARY));
        }
        if (want && (live < best_live || (live == best_live && k->sequence < best_seq))) {
            best = b;
            best_live = live;
            best_seq = k->sequence;
        }
    }
    return best;
}

JIM_COLD static void gc_abandon(jim_fs *fs, int pin)
{
    if (pin && fs->gc_block) {
        fs->blocks[fs->gc_block].state |= B_PINNED;
    }
    fs->gc_block = 0;
    fs->gc_have = 0;
}

/* A step of collecting: 1 a NAND operation done, 0 nothing to collect (or blocked). */
JIM_COLD static int gc_step(jim_fs *fs)
{
    if (!fs->gc_block) {
        const uint32_t key = fs->stats.programs + fs->stats.erases * 7u + fs->gen * 13u + fs->stats.blocks_free;
        if (!fs->gc_urgent && !fs->gc_hard && key == fs->gc_idle_gen) {
            return 0;
        }
        fs->gc_block = gc_pick(fs);
        if (!fs->gc_block) {
            fs->gc_idle_gen = key;
            return 0;
        }
        fs->gc_phase = G_TAGS;
        fs->gc_page = 0;
        fs->gc_have = 0;
        fill(fs->gc_valid, 0, PAGES);
    }
    const uint32_t b = fs->gc_block;
    jim_fs_block *k = &fs->blocks[b];
    uint8_t *spare = fs->gc_copy + PAGE;
    if (fs->gc_phase == G_TAGS) {
        if ((k->state & B_SUMMARY) && fs->gc_page == 0) { /* its summary: one read */
            fs->gc_page = PAGES; /* (if it doesn't hold, the tags page by page below) */
            uint16_t ecc[6];
            if (!rd(fs, b, DATA_PAGES, PAGE, spare, SPARE) &&
                !rd_parts(fs, b, DATA_PAGES, 0, 3u, fs->gc_copy, ecc, 0, 0)) {
                jim_yaffs_tags st;
                int ok = !jim_yaffs_tags_of(spare, &st) && st.sequence == k->sequence &&
                         st.object == JIM_YAFFS_SUMMARY_OBJECT;
                for (uint32_t part = 0; ok && part < 3u; part++) {
                    ok = jim_yaffs_correct_part_ecc(fs->gc_copy + 256u * part, spare, part, ecc + 2u * part) >= 0;
                }
                if (ok) {
                    for (uint32_t p = 0; p < DATA_PAGES; p++) {
                        const uint8_t *e = fs->gc_copy + 12u * p;
                        fs->gc_tags[p] = (jim_yaffs_tags){ k->sequence, jim_yaffs_le32(e), jim_yaffs_le32(e + 4),
                                                           jim_yaffs_le32(e + 8) };
                        fs->gc_valid[p] = fs->gc_tags[p].object ? 1u : 2u; /* 2: a gap, read below */
                    }
                    fs->gc_phase = G_GAPS;
                    fs->gc_page = 0;
                    return 1;
                }
            }
            fs->gc_page = 0;
            k->state &= (uint8_t)~B_SUMMARY;
            return 1;
        }
        for (uint32_t n = 0; n < GC_SPARES && fs->gc_page < PAGES; n++, fs->gc_page++) {
            const uint32_t p = fs->gc_page;
            jim_yaffs_tags t;
            if (rd(fs, b, p, PAGE, spare, 32u)) {
                gc_abandon(fs, 1);
                return 1;
            }
            const int erased = jim_yaffs_le32(spare + 4) == 0xFFFFFFFFu && jim_yaffs_le32(spare + 8) == 0xFFFFFFFFu;
            if (erased) {
                fs->gc_page = PAGES;
                break;
            }
            if (jim_yaffs_tags_of(spare, &t) || t.sequence != k->sequence) {
                continue; /* unreadable tags, or not this block's writing: nothing the index points at */
            }
            fs->gc_tags[p] = t;
            fs->gc_valid[p] = 1;
        }
        if (fs->gc_page < PAGES) {
            return 1;
        }
        fs->gc_phase = G_GAPS;
        fs->gc_page = 0;
        return 1;
    }
    if (fs->gc_phase == G_GAPS) {
        int did = 0;
        for (uint32_t n = 0; n < GC_SPARES && fs->gc_page < PAGES; fs->gc_page++) {
            const uint32_t p = fs->gc_page;
            if (fs->gc_valid[p] != 2u) {
                continue;
            }
            n++;
            did = 1;
            jim_yaffs_tags t;
            fs->gc_valid[p] = 0;
            if (!rd(fs, b, p, PAGE, spare, 32u) && !jim_yaffs_tags_of(spare, &t) && t.sequence == k->sequence) {
                fs->gc_tags[p] = t;
                fs->gc_valid[p] = 1;
            }
        }
        if (fs->gc_page < PAGES) {
            return 1;
        }
        uint32_t live = 0; /* the block's live pages counted again, and TE-BOOT's files never moved */
        for (uint32_t p = 0; p < PAGES; p++) {
            if (page_live(fs, p)) {
                live++;
                const jim_yaffs_tags *t = &fs->gc_tags[p];
                const jim_fs_object *o = find(fs, t->object & 0x0FFFFFFFu);
                if (o && (o->flags & O_PROTECTED)) {
                    gc_abandon(fs, 1);
                    return 1;
                }
            }
        }
        k->live = (uint16_t)live;
        fs->space_ok = 0;
        fs->gc_phase = G_MOVE;
        fs->gc_page = 0;
        return did;
    }
    if (fs->gc_phase == G_MOVE) {
        while (fs->gc_page < PAGES && !page_live(fs, fs->gc_page)) {
            fs->gc_page++;
            fs->gc_have = 0;
        }
        if (fs->gc_page == PAGES) {
            fs->gc_phase = G_ERASE;
            return 0;
        }
        const uint32_t p = fs->gc_page;
        if (fs->gc_have != p + 1u) {
            uint16_t ecc[16];
            if (rd_parts(fs, b, p, 0, PAGE / 256u, fs->gc_copy, ecc, spare, SPARE)) {
                gc_abandon(fs, 1);
                return 1;
            }
            jim_yaffs_tags t;
            int ok = !jim_yaffs_tags_of(spare, &t) && t.object == fs->gc_tags[p].object &&
                     t.chunk == fs->gc_tags[p].chunk;
            for (uint32_t part = 0; ok && part < 8u; part++) {
                const int c = jim_yaffs_correct_part_ecc(fs->gc_copy + 256u * part, spare, part, ecc + 2u * part);
                ok = c >= 0;
                fs->stats.ecc_fixed += c > 0;
            }
            if (!ok) { /* a live page it can't read whole: the block stays, the data with it */
                fs->stats.ecc_failed++;
                gc_abandon(fs, 1);
                return 1;
            }
            fs->gc_tags[p].bytes = t.bytes;
            fs->gc_have = p + 1u;
            return 1;
        }
        jim_yaffs_tags t = fs->gc_tags[p];
        if (t.chunk == 0) { /* a header without extra information (mkyaffs2's): given it, from the header itself,
                             * since only a chunk id other than 0 is well-formed (E124) */
            const uint8_t *h = fs->gc_copy;
            jim_yaffs_header_tags(&t, 0, t.object & 0x0FFFFFFFu, jim_yaffs_le32(h) & 15u, jim_yaffs_le32(h + 4) & MAX_ID,
                                  jim_yaffs_le32(h + 292), jim_yaffs_le32(h + 508) == 1u);
        }
        uint32_t addr;
        const int r = put(fs, &t, fs->gc_copy, 1, &addr);
        if (r != 2) {
            return r > 0 ? 1 : 0;
        }
        if (t.chunk == 0 || (t.chunk & JIM_YAFFS_HEADER_FLAG)) {
            jim_fs_object *o = find(fs, t.object & 0x0FFFFFFFu);
            live_add(fs, o->header, -1);
            o->header = addr;
            o->pages++;
            live_add(fs, addr, 1);
        } else {
            jim_fs_object *o = find(fs, t.object);
            live_add(fs, map_get(fs, o, t.chunk), -1);
            map_set(fs, o, t.chunk, addr);
            o->pages++;
            live_add(fs, addr, 1);
        }
        fs->stats.gc_copies++;
        fs->gc_page++;
        fs->gc_have = 0;
        return 1;
    }
    /* G_ERASE: nothing live, checked against its tags just now */
    for (uint32_t p = 0; p < PAGES; p++) {
        if (page_live(fs, p)) {
            fs->gc_phase = G_MOVE;
            fs->gc_page = 0;
            return 0;
        }
    }
    if (!fs->checkpoint_dropped && drop_checkpoint_step(fs)) {
        return 1;
    }
    const int retire = (k->state & B_STATE) == B_RETIRE;
    fs->stats.erases += !retire;
    if (retire || fs->flash.erase(fs->flash.ctx, b)) {
        (void)fs->flash.mark_bad(fs->flash.ctx, b);
        fs->stats.marked_bad++;
        set_state(fs, b, B_BAD);
    } else {
        set_state(fs, b, B_ERASED);
        fs->stats.gc_erases++;
    }
    k->state &= (uint8_t)~(B_SUMMARY | B_PINNED);
    k->sequence = 0;
    k->used = 0;
    k->live = 0;
    fs->space_ok = 0;
    if (fs->cache_addr >> 6 == b) {
        fs->cache_addr = 0;
    }
    for (uint32_t p = 0; p < PAGES; p++) { /* each object's pages: one fewer */
        const jim_yaffs_tags *t = &fs->gc_tags[p];
        if (!fs->gc_valid[p] || t->object == NO_OBJECT || (t->object & 0x0FFFFFFFu) <= JIM_YAFFS_SUMMARY_OBJECT) {
            continue;
        }
        jim_fs_object *o = find(fs, t->object & 0x0FFFFFFFu);
        if (!o || !o->pages) {
            continue;
        }
        o->pages--;
        if (!(o->flags & (O_LIVE | O_PENDING | O_VISIBLE))) {
            if (o->pages == 1u && o->header >> 6 != b) {
                live_add(fs, o->header, -1); /* its removal no longer needed */
            }
            if (o->pages == 0) {
                drop_object(fs, o);
            }
        }
    }
    gc_abandon(fs, 0);
    return 1;
}

/* ---- mounting ---- */

JIM_COLD static int take(jim_fs *fs, uint32_t b, uint32_t p, const jim_yaffs_tags *t);

/* A header with no extra information in its tags (mkyaffs2's): its type, parent, size and name read now. */
JIM_COLD static int read_header(jim_fs *fs, uint32_t addr, uint32_t *type, uint32_t *parent, uint32_t *size,
                                int names)
{
    fs->cache_addr = 0;
    if (cache_load(fs, addr, 0, 1)) {
        return -1;
    }
    const uint8_t *h = fs->cache;
    *type = jim_yaffs_le32(h);
    *parent = jim_yaffs_le32(h + 4);
    *size = jim_yaffs_le32(h + 292);
    (void)names;
    return 0;
}

JIM_COLD static int take(jim_fs *fs, uint32_t b, uint32_t p, const jim_yaffs_tags *t)
{
    const uint32_t obj = t->object, chunk = t->chunk, addr = b << 6 | p;
    if (obj == 0 || obj == NO_OBJECT) {
        return 0;
    }
    const int header = chunk == 0 || (chunk & JIM_YAFFS_HEADER_FLAG);
    const uint32_t id = header ? obj & 0x0FFFFFFFu : obj;
    if (id <= JIM_YAFFS_SUMMARY_OBJECT || id > 0x0FFFFFFFu) {
        return 0;
    }
    jim_fs_object *o = find(fs, id);
    if (!o && !(o = add_object(fs, id))) {
        fs->stats.fail = 1; /* the object table full */
        return -1;
    }
    o->pages++;
    if (id >= fs->next_id) {
        fs->next_id = id + 1u;
    }
    if (header) {
        if (o->flags & O_KNOWN) {
            return 0; /* an older header */
        }
        o->header = addr;
        uint32_t type, parent, size;
        if (chunk & JIM_YAFFS_HEADER_FLAG) {
            type = obj >> 28;
            parent = chunk & MAX_ID;
            size = t->bytes;
        } else if (read_header(fs, addr, &type, &parent, &size, 0)) {
            type = 0; /* unreadable: kept as it is, data and all (never collected, never shown) */
            parent = 0;
            size = 0;
        }
        if (type == JIM_YAFFS_FILE && chunks_of(size) > MAX_CHUNK) {
            fs->stats.odd_headers++; /* a size no file here can have: kept as unreadable, data and all */
            type = 0;
            parent = 0;
            size = 0;
        }
        o->type = (uint8_t)type;
        o->parent = parent;
        const int live = type <= JIM_YAFFS_SPECIAL && parent != JIM_YAFFS_UNLINKED && parent != JIM_YAFFS_DELETED &&
                         parent != 0;
        o->size = live && type == JIM_YAFFS_FILE ? size : 0;
        o->flags |= O_KNOWN | (live || type == 0 ? O_LIVE : 0u);
        if (type == 0) {
            o->flags |= O_GROW;
        } else if (live && type == JIM_YAFFS_FILE) {
            const uint32_t n = chunks_of(size);
            if (o->flags & O_GROW) {
                map_trim(fs, o, n, 0); /* newer data past its size: not the file's */
            }
            o->flags &= (uint8_t)~O_GROW;
            if (map_grow(fs, o, n)) {
                fs->stats.fail = 3; /* the chunk pool full */
                return -1;
            }
        } else {
            map_free(fs, o);
            o->flags &= (uint8_t)~O_GROW;
        }
        return 0;
    }
    if (chunk > MAX_CHUNK || t->bytes > PAGE) {
        return 0;
    }
    if ((o->flags & O_KNOWN) && !(o->flags & O_GROW)) {
        if ((o->flags & O_LIVE) && o->type == JIM_YAFFS_FILE && chunk <= o->map_n && !map_get(fs, o, chunk)) {
            map_set(fs, o, chunk, addr); /* its newest copy: blocks come newest first */
        }
        return 0;
    }
    o->flags |= O_GROW; /* data newer than any header of it: kept until its header says */
    if (map_grow(fs, o, chunk)) {
        fs->stats.fail = 4; /* the chunk pool full (data before its header) */
        return -1;
    }
    if (!map_get(fs, o, chunk)) {
        map_set(fs, o, chunk, addr);
    }
    return 0;
}

/* Newest first, a shell sort resumed where the last step stopped (fs->sort_gap, fs->sort_i; gap 0: begin): about
 * SORT_BUDGET moves a step. In one step 1510 blocks took 47 ms on the unit (every read from SDRAM, E150). 1: done. */
#define SORT_BUDGET 1500u
JIM_COLD static int sort_blocks(jim_fs *fs, uint32_t n)
{
    uint16_t *a = fs->order;
    if (!fs->sort_gap) {
        fs->sort_gap = n / 2u;
        fs->sort_i = fs->sort_gap;
    }
    uint32_t spent = 0;
    for (uint32_t gap = fs->sort_gap; gap; gap /= 2u, fs->sort_i = gap) {
        for (uint32_t i = fs->sort_i; i < n; i++) {
            if (spent >= SORT_BUDGET) {
                fs->sort_gap = gap;
                fs->sort_i = i;
                return 0;
            }
            const uint16_t v = a[i];
            const uint32_t s = fs->blocks[v].sequence;
            uint32_t j = i;
            for (; j >= gap && fs->blocks[a[j - gap]].sequence < s; j -= gap) {
                a[j] = a[j - gap];
                spent++;
            }
            a[j] = v;
            spent++;
        }
    } /* (each next gap starts at its i = gap) */
    fs->sort_gap = 0;
    return 1;
}

/* 1 if header page a is newer than b */
JIM_COLD static int newer(const jim_fs *fs, uint32_t a, uint32_t b)
{
    const uint32_t sa = fs->blocks[a >> 6].sequence, sb = fs->blocks[b >> 6].sequence;
    return sa != sb ? sa > sb : (a & 63u) > (b & 63u);
}

JIM_COLD static void cleanup(jim_fs *fs, jim_fs_object *o)
{
    jim_fs_op *op = (o->flags & O_LIVE) && o->type ? push(fs, OP_REMOVE, o, 0, 0, 1) : 0;
    o->flags |= O_PENDING; /* (no room to queue it: left as it is, not shown) */
    o->op = op ? (uint16_t)((op - fs->ops) + 1) : 0;
}

JIM_COLD static void resolve(jim_fs *fs)
{
    jim_fs_object *root = find(fs, JIM_YAFFS_ROOT);
    if (!root) {
        root = add_object(fs, JIM_YAFFS_ROOT);
    }
    if (!root) {
        fs->state = JIM_FS_FAILED;
        return;
    }
    root->type = JIM_YAFFS_DIR;
    root->parent = JIM_YAFFS_ROOT;
    root->flags |= O_KNOWN | O_LIVE | O_VISIBLE;
    for (uint32_t s = 0; s < JIM_FS_OBJECTS; s++) { /* data never given a header: not a file anyone can open */
        jim_fs_object *o = &fs->objects[s];
        if (o->flags && !(o->flags & O_KNOWN)) {
            map_free(fs, o);
            o->flags &= (uint8_t)~O_GROW;
        }
    }
    for (int changed = 1, pass = 0; changed && pass < 64; pass++) {
        changed = 0;
        for (uint32_t s = 0; s < JIM_FS_OBJECTS; s++) {
            jim_fs_object *o = &fs->objects[s];
            if (!(o->flags & O_LIVE) || (o->flags & (O_VISIBLE | O_PENDING)) || o == root || !o->type ||
                o->name == NO_NAME || o->type > JIM_YAFFS_SPECIAL) {
                continue;
            }
            const jim_fs_object *parent = find(fs, o->parent);
            if (!parent || !(parent->flags & O_VISIBLE) || parent->type != JIM_YAFFS_DIR) {
                continue;
            }
            changed = 1;
            const char *name = name_of(fs, o);
            if (is_temp(name)) {
                cleanup(fs, o); /* a write cut short: the file it would have replaced is still there */
                continue;
            }
            jim_fs_object *other = lookup_in(fs, o->parent, name, length(name));
            if (other) { /* a rename over it cut before its removal: the newer one wins */
                jim_fs_object *loser = newer(fs, o->header, other->header) ? other : o;
                if (loser == other) {
                    hide(fs, other);
                    show(fs, o);
                }
                if (loser->type == JIM_YAFFS_FILE) {
                    cleanup(fs, loser);
                } else {
                    loser->flags |= O_PENDING; /* (a directory: left as it is, not shown) */
                }
                continue;
            }
            show(fs, o);
            if (o->parent == JIM_YAFFS_ROOT &&
                (!compare(name, protected_names[0]) || !compare(name, protected_names[1]))) {
                o->flags |= O_PROTECTED;
            }
        }
    }
    for (uint32_t s = 0; s < JIM_FS_OBJECTS; s++) { /* the directories set aside above: just not shown */
        jim_fs_object *o = &fs->objects[s];
        if (o->flags && (o->flags & O_PENDING) && !o->op && o->type == JIM_YAFFS_DIR) {
            int queued = 0;
            for (uint32_t i = 0; i < fs->op_count; i++) {
                queued |= op_at(fs, i)->obj == s;
            }
            if (!queued) {
                o->flags &= (uint8_t)~O_PENDING;
            }
        }
    }
    if (fs->next_id < FIRST_ID || fs->next_id > MAX_ID) {
        fs->next_id = FIRST_ID;
    }
}

JIM_COLD static int mount_step(jim_fs *fs)
{
    fs->budget = 0;
    fs->stats.mount_steps++;
    switch (fs->phase) {
    case M_CLEAR: {
        if (fs->at == 0) {
            fill(fs->blocks, 0, BLOCKS * (uint32_t)sizeof(jim_fs_block));
            fs->space_ok = 0;
            fill(fs->id_hash, 0, ID_HASH * 2u);
            fill(fs->name_hash, 0, NAME_HASH * 2u);
        }
        const uint32_t n = 256u, end = fs->at + n < JIM_FS_OBJECTS ? fs->at + n : JIM_FS_OBJECTS;
        fill(&fs->objects[fs->at], 0, (end - fs->at) * (uint32_t)sizeof(jim_fs_object));
        fs->at = end;
        if (end == JIM_FS_OBJECTS) {
            fs->phase = M_CLASSIFY;
            fs->at = FIRST;
            fs->list_count = 0; /* (the used blocks, counted into fs->order) */
        }
        return 1;
    }
    case M_CLASSIFY:
        while (fs->at < BLOCKS && fs->budget < STEP_BUDGET) {
            const uint32_t b = fs->at++;
            uint8_t s[8];
            if (rd(fs, b, 0, PAGE, s, sizeof s)) {
                set_state(fs, b, B_BAD); /* unreadable: never touched (not marked: nothing is written here) */
                continue;
            }
            const uint32_t seq = jim_yaffs_le32(s + 4);
            fs->blocks[b].sequence = seq;
            if (s[0] != 0xFFu) {
                set_state(fs, b, B_BAD);
            } else if (seq == 0xFFFFFFFFu) {
                set_state(fs, b, B_FREE);
            } else if (seq == JIM_YAFFS_CHECKPOINT_SEQUENCE) {
                set_state(fs, b, B_CKPT);
            } else {
                set_state(fs, b, B_USED);
                fs->order[fs->list_count++] = (uint16_t)b;
                fs->max_sequence = seq > fs->max_sequence ? seq : fs->max_sequence;
            }
        }
        if (fs->at == BLOCKS) {
            fs->phase = M_SORT;
            fs->sort_gap = 0; /* a sort begins */
        }
        return 1;
    case M_SORT:
        if (!sort_blocks(fs, fs->list_count)) {
            return 1; /* more to sort: next step */
        }
        fs->phase = M_SCAN;
        fs->at = 0;
        fs->page = SC_START;
        return 1;
    case M_SCAN:
        while (fs->at < fs->list_count && fs->budget < STEP_BUDGET) {
            const uint32_t b = fs->order[fs->at];
            jim_fs_block *k = &fs->blocks[b];
            uint8_t *spare = fs->cache + PAGE;
            fs->cache_addr = 0;
            if (fs->page == SC_START) {
                fill(fs->gc_valid, 0, PAGES);
                jim_yaffs_tags st;
                uint16_t ecc[6];
                int summary = !rd(fs, b, DATA_PAGES, PAGE, spare, 44u) && !jim_yaffs_tags_of(spare, &st) &&
                              st.sequence == k->sequence && st.object == JIM_YAFFS_SUMMARY_OBJECT &&
                              st.bytes == JIM_YAFFS_SUMMARY_BYTES &&
                              !rd_parts(fs, b, DATA_PAGES, 0, 3u, fs->cache, ecc, 0, 0);
                for (uint32_t part = 0; summary && part < 3u; part++) {
                    const int c = jim_yaffs_correct_part_ecc(fs->cache + 256u * part, spare, part, ecc + 2u * part);
                    summary = c >= 0;
                    fs->stats.ecc_fixed += c > 0;
                }
                if (summary) {
                    for (uint32_t p = 0; p < DATA_PAGES; p++) {
                        const uint8_t *e = fs->cache + 12u * p;
                        fs->gc_tags[p] = (jim_yaffs_tags){ k->sequence, jim_yaffs_le32(e), jim_yaffs_le32(e + 4),
                                                           jim_yaffs_le32(e + 8) };
                        fs->gc_valid[p] = fs->gc_tags[p].object ? 1u : 2u;
                    }
                    k->state |= B_SUMMARY;
                    k->used = PAGES;
                    fs->space_ok = 0;
                    fs->tag_count = DATA_PAGES;
                    fs->stats.summaries++;
                    fs->page = SC_GAPS;
                    fs->gc_page = 0;
                } else {
                    fs->stats.no_summary++;
                    fs->tag_count = 0;
                    fs->page = SC_TAGS;
                }
                continue;
            }
            if (fs->page == SC_GAPS) {
                while (fs->gc_page < DATA_PAGES && fs->budget < STEP_BUDGET) {
                    const uint32_t p = fs->gc_page++;
                    if (fs->gc_valid[p] != 2u) {
                        continue;
                    }
                    fs->stats.summary_gaps++;
                    jim_yaffs_tags t;
                    fs->gc_valid[p] = 0;
                    if (!rd(fs, b, p, PAGE, spare, 32u) && !jim_yaffs_tags_of(spare, &t) && t.sequence == k->sequence) {
                        fs->gc_tags[p] = t;
                        fs->gc_valid[p] = 1;
                    }
                }
                if (fs->gc_page == DATA_PAGES) {
                    fs->page = SC_TAKE;
                }
                continue;
            }
            if (fs->page == SC_TAGS) {
                while (fs->tag_count < PAGES && fs->budget < STEP_BUDGET) {
                    const uint32_t p = fs->tag_count;
                    jim_yaffs_tags t;
                    if (rd(fs, b, p, PAGE, spare, 32u)) {
                        fs->tag_count = PAGES; /* unreadable: what was read so far */
                        break;
                    }
                    if (jim_yaffs_le32(spare + 4) == 0xFFFFFFFFu && jim_yaffs_le32(spare + 8) == 0xFFFFFFFFu) {
                        break; /* erased: the end of this block's writing */
                    }
                    fs->tag_count++;
                    if (jim_yaffs_tags_of(spare, &t) || t.sequence != k->sequence) {
                        continue;
                    }
                    fs->gc_tags[p] = t;
                    fs->gc_valid[p] = 1;
                }
                if (fs->tag_count == PAGES || fs->budget < STEP_BUDGET) {
                    k->used = (uint8_t)fs->tag_count;
                    fs->space_ok = 0;
                    fs->page = SC_TAKE;
                }
                continue;
            }
            for (uint32_t p = PAGES; p-- > 0;) { /* SC_TAKE: newest page first */
                if (fs->gc_valid[p] == 1u && take(fs, b, p, &fs->gc_tags[p])) {
                    fs->state = JIM_FS_FAILED; /* the index's memory is too small */
                    return -1;
                }
            }
            fs->at++;
            fs->page = SC_START;
        }
        if (fs->at == fs->list_count) {
            fs->phase = M_NAMES;
            fs->at = 0;
        }
        return 1;
    case M_NAMES:
        while (fs->at < JIM_FS_OBJECTS && fs->budget < STEP_BUDGET) {
            jim_fs_object *o = &fs->objects[fs->at++];
            if (!(o->flags & O_LIVE) || !o->type || o->name != NO_NAME || !o->header) {
                continue;
            }
            fs->cache_addr = 0;
            if (cache_load(fs, o->header, 0, 0)) {
                continue; /* unreadable: not shown */
            }
            uint32_t n = 0;
            while (n < 246u && fs->cache[10u + n]) {
                n++;
            }
            if (n == 246u && cache_load(fs, o->header, 1, 1) == 0) {
                while (n < JIM_YAFFS_NAME_MAX && fs->cache[10u + n]) {
                    n++;
                }
            }
            if (n && set_name(fs, o, (const char *)fs->cache + 10, n)) {
                fs->state = JIM_FS_FAILED;
                return -1;
            }
        }
        fs->cache_addr = 0;
        if (fs->at == JIM_FS_OBJECTS) {
            fs->phase = M_RESOLVE;
        }
        return 1;
    case M_RESOLVE:
        resolve(fs);
        if (fs->state == JIM_FS_FAILED) {
            return -1;
        }
        for (uint32_t b = FIRST; b < BLOCKS; b++) {
            fs->blocks[b].live = 0;
        }
        fs->space_ok = 0;
        fs->phase = M_LIVE;
        fs->at = 0;
        fs->live_c = 0;
        return 1;
    default: { /* M_LIVE: the pages each block's live ones; a bounded number of map entries a step, resuming inside a
              * file's map (one big file's map in a step was 202 ms on the unit, E135) */
        uint32_t entries = 0;
        while (fs->at < JIM_FS_OBJECTS && entries < LIVE_STEP) {
            const jim_fs_object *o = &fs->objects[fs->at];
            if (!o->flags) {
                fs->at++;
                continue;
            }
            if (fs->live_c == 0) {
                if (o->header && ((o->flags & O_LIVE) || o->pages > 1u)) {
                    live_add(fs, o->header, 1);
                }
                fs->live_c = 1;
            }
            for (; fs->live_c <= o->map_n && entries < LIVE_STEP; fs->live_c++, entries++) {
                const uint32_t a = map_get(fs, o, fs->live_c);
                live_add(fs, a, 1);
                fs->stats.chunks += a != 0;
            }
            if (fs->live_c > o->map_n) {
                fs->live_c = 0;
                fs->at++;
            }
            entries++;
        }
        if (fs->at == JIM_FS_OBJECTS) { /* (the maps' pool is compacted when it needs room: map_grow) */
            fs->state = JIM_FS_READY;
            fs->gen++;
        }
        return 1;
    }
    }
}

/* ---- the public calls ---- */

JIM_COLD static void *carve(uint8_t **at, uint32_t *left, uint32_t bytes)
{
    bytes = (bytes + 7u) & ~7u;
    if (bytes > *left) {
        return 0;
    }
    void *p = *at;
    *at += bytes;
    *left -= bytes;
    return p;
}

JIM_COLD int jim_fs_begin(jim_fs *fs, jim_fs_flash flash, void *index, uint32_t index_bytes, void *queue,
                          uint32_t queue_bytes)
{
    *fs = (jim_fs){ 0 };
    fs->flash = flash;
    fs->state = JIM_FS_FAILED;
    uint8_t *at = (uint8_t *)(((uintptr_t)index + 7u) & ~(uintptr_t)7u);
    uint32_t left = index_bytes - (uint32_t)(at - (uint8_t *)index);
    fs->blocks = carve(&at, &left, BLOCKS * (uint32_t)sizeof(jim_fs_block));
    fs->objects = carve(&at, &left, JIM_FS_OBJECTS * (uint32_t)sizeof(jim_fs_object));
    fs->id_hash = carve(&at, &left, ID_HASH * 2u);
    fs->name_hash = carve(&at, &left, NAME_HASH * 2u);
    fs->order = carve(&at, &left, JIM_FS_OBJECTS * 2u);
    fs->list = carve(&at, &left, JIM_FS_LIST_MAX * 2u);
    fs->ops = carve(&at, &left, JIM_FS_OPS * (uint32_t)sizeof(jim_fs_op));
    fs->summary = carve(&at, &left, JIM_YAFFS_SUMMARY_BYTES);
    fs->data = carve(&at, &left, PAGE);
    fs->spare = carve(&at, &left, SPARE);
    fs->gc_tags = carve(&at, &left, PAGES * (uint32_t)sizeof(jim_yaffs_tags));
    fs->gc_valid = carve(&at, &left, PAGES);
    fs->gc_copy = carve(&at, &left, PAGE + SPARE);
    fs->cache = carve(&at, &left, PAGE + SPARE);
    fs->stream_page = carve(&at, &left, PAGE);
    fs->stream_first = carve(&at, &left, PAGE);
    fs->names_max = NAMES_BYTES;
    fs->names = carve(&at, &left, NAMES_BYTES);
    fs->pool = at;
    fs->pool_max = left / 3u;
    fs->ring = queue;
    fs->ring_size = queue_bytes;
    if (!fs->names || !fs->stream_first || fs->pool_max < 16384u || !queue || queue_bytes < 2u * PAGE) {
        return -1;
    }
    fs->state = JIM_FS_MOUNTING;
    fs->phase = M_CLEAR;
    return 0;
}

JIM_COLD int jim_fs_tick(jim_fs *fs)
{
    if (fs->state == JIM_FS_MOUNTING) {
        return mount_step(fs) < 0 ? -1 : 1;
    }
    if (fs->state != JIM_FS_READY) {
        return -1;
    }
    fs->gc_urgent = fs->stats.blocks_free <= JIM_YAFFS_RESERVE + HEADROOM + 1u;
    if (fs->gc_urgent && fs->op_count && gc_step(fs)) {
        return 1; /* room first */
    }
    const int r = queue_step(fs);
    if (r > 0) {
        return 1;
    }
    return gc_step(fs); /* the queue empty (or waiting for room): the background's collecting */
}

JIM_COLD int jim_fs_idle(const jim_fs *fs)
{
    return fs->state != JIM_FS_MOUNTING && !fs->op_count && !fs->gc_block;
}

/* The path's object (visible), or null. "" and "/" the root. */
JIM_COLD static jim_fs_object *lookup(const jim_fs *fs, const char *path)
{
    jim_fs_object *at = find(fs, JIM_YAFFS_ROOT);
    while (*path == '/') {
        path++;
    }
    while (at && *path) {
        uint32_t n = 0;
        while (path[n] && path[n] != '/') {
            n++;
        }
        at = at->type == JIM_YAFFS_DIR ? lookup_in(fs, at->id, path, n) : 0;
        path += n;
        while (*path == '/') {
            path++;
        }
    }
    return at;
}

JIM_COLD int jim_fs_protected(const char *path)
{
    while (*path == '/') {
        path++;
    }
    return !compare(path, protected_names[0]) || !compare(path, protected_names[1]);
}

JIM_COLD static int name_ok(const char *name, uint32_t n)
{
    if (n == 0 || n > JIM_YAFFS_NAME_MAX || (n == 1 && name[0] == '.') || (n == 2 && name[0] == '.' && name[1] == '.')) {
        return 0;
    }
    char copy_[JIM_YAFFS_NAME_MAX + 1u];
    for (uint32_t i = 0; i < n; i++) {
        copy_[i] = name[i];
    }
    copy_[n] = 0;
    return !is_temp(copy_);
}

JIM_COLD static uint32_t new_id(jim_fs *fs)
{
    for (uint32_t n = 0; n <= MAX_ID; n++) {
        uint32_t id = fs->next_id++;
        if (fs->next_id > MAX_ID) {
            fs->next_id = FIRST_ID;
        }
        if (id >= FIRST_ID && id <= MAX_ID && !find(fs, id)) {
            return id;
        }
    }
    return 0;
}

/* A new object, not shown yet: null if the index is full. */
JIM_COLD static jim_fs_object *create(jim_fs *fs, uint32_t type, uint32_t parent, const char *name, uint32_t n)
{
    const uint32_t id = new_id(fs);
    jim_fs_object *o = id ? add_object(fs, id) : 0;
    if (!o) {
        return 0;
    }
    o->type = (uint8_t)type;
    o->parent = parent;
    o->flags |= O_KNOWN | O_PENDING;
    if (set_name(fs, o, name, n)) {
        drop_object(fs, o);
        return 0;
    }
    return o;
}

/* The pages the NAND can still take for JimOS (the reserve and headroom kept), less what is queued. */
JIM_COLD static uint32_t room_pages(const jim_fs *fs)
{
    const uint32_t keep = JIM_YAFFS_RESERVE + HEADROOM;
    uint32_t room = fs->stats.blocks_free > keep ? (fs->stats.blocks_free - keep) * DATA_PAGES : 0u;
    room += fs->cur ? DATA_PAGES - fs->cur_page : 0u;
    uint32_t dead = 0;
    for (uint32_t b = FIRST; b < BLOCKS; b++) {
        const jim_fs_block *k = &fs->blocks[b];
        if ((k->state & B_STATE) == B_USED && b != fs->cur && !(k->state & B_PINNED)) {
            const uint32_t usable = k->used > DATA_PAGES ? DATA_PAGES : k->used;
            dead += usable > k->live ? usable - k->live : 0u;
        }
    }
    room += dead - dead / 8u;
    return room > fs->stats.queued_pages ? room - fs->stats.queued_pages : 0u;
}

/* The directory holding `path`'s last part, made (queued) if `make`; *name, *n that part. Null if none. */
JIM_COLD static jim_fs_object *parent_of(jim_fs *fs, const char *path, int make, const char **name, uint32_t *n)
{
    jim_fs_object *at = find(fs, JIM_YAFFS_ROOT);
    while (*path == '/') {
        path++;
    }
    for (const char *p = path; *p;) { /* every part a good name before any directory is made */
        uint32_t k = 0;
        while (p[k] && p[k] != '/') {
            k++;
        }
        if (!name_ok(p, k)) {
            return 0;
        }
        p += k;
        while (*p == '/') {
            p++;
        }
    }
    for (;;) {
        uint32_t k = 0;
        while (path[k] && path[k] != '/') {
            k++;
        }
        const char *rest = path + k;
        while (*rest == '/') {
            rest++;
        }
        if (!*rest) {
            *name = path;
            *n = k;
            return name_ok(path, k) ? at : 0;
        }
        if (!name_ok(path, k)) {
            return 0;
        }
        jim_fs_object *next = lookup_in(fs, at->id, path, k);
        if (!next && make) {
            if (fs->op_count >= JIM_FS_OPS || room_pages(fs) < 1u) {
                return 0;
            }
            next = create(fs, JIM_YAFFS_DIR, at->id, path, k);
            if (!next) {
                return 0;
            }
            jim_fs_op *op = push(fs, OP_MKDIR, next, 0, 0, 1);
            next->op = (uint16_t)((op - fs->ops) + 1);
            show(fs, next);
        }
        if (!next || next->type != JIM_YAFFS_DIR) {
            return 0;
        }
        at = next;
        path = rest;
    }
}

/* The op that would write o, still untouched (never started): cancelled, and o dropped. 1 if it was. */
JIM_COLD static int cancel(jim_fs *fs, jim_fs_object *o)
{
    if (!(o->flags & O_PENDING) || !o->op) {
        return 0;
    }
    jim_fs_op *op = &fs->ops[o->op - 1u];
    if (op->state != OPS_QUEUED || (o->flags & O_LIVE)) {
        return 0;
    }
    op_finish(fs, op, OPS_CANCELLED);
    hide(fs, o);
    drop_object(fs, o);
    return 1;
}

/* A whole file of `size` bytes at `path` queued, its bytes not there yet (the op FILLING, the file not shown): the
 * object, or null (jim_fs_write's refusals). */
JIM_COLD static jim_fs_object *write_open(jim_fs *fs, const char *path, uint32_t size)
{
    const char *name;
    uint32_t n;
    if (fs->state != JIM_FS_READY || jim_fs_protected(path) || chunks_of(size) > MAX_CHUNK ||
        fs->op_count + 4u > JIM_FS_OPS || room_pages(fs) < chunks_of(size) + 3u + 4u) {
        return 0;
    }
    jim_fs_object *dir = parent_of(fs, path, 1, &name, &n);
    const jim_fs_object *old = dir ? lookup_in(fs, dir->id, name, n) : 0;
    if (!dir || (old && old->type != JIM_YAFFS_FILE)) {
        return 0;
    }
    jim_fs_object *o = create(fs, JIM_YAFFS_FILE, dir->id, name, n);
    uint32_t at;
    if (!o || map_grow(fs, o, chunks_of(size)) || ring_alloc(fs, size, &at)) {
        if (o) {
            drop_object(fs, o);
        }
        return 0;
    }
    o->size = size;
    jim_fs_op *op = push(fs, OP_WRITE, o, at, size, chunks_of(size) + 3u);
    op->state = OPS_FILLING;
    o->op = (uint16_t)((op - fs->ops) + 1);
    return o;
}

/* Its bytes are all in the queue's memory: written from the next pass, and the file read from now on (the one it
 * replaces hidden; one of that name still queued and untouched, cancelled). 0, or -1: a directory took its name
 * meanwhile (dropped, nothing of it written). A file of its name asked for after it (while its parts came) is the
 * newer: that one stays, and this one is dropped as if replaced at once (0). */
JIM_COLD static int write_close(jim_fs *fs, jim_fs_object *o)
{
    const char *name = name_of(fs, o);
    jim_fs_op *op = &fs->ops[o->op - 1u];
    jim_fs_object *old = lookup_in(fs, o->parent, name, length(name));
    const uint32_t mine = (uint32_t)(op - fs->ops) + JIM_FS_OPS - fs->op_head;
    const int newer = old && (old->flags & O_PENDING) && old->op &&
                      (old->op - 1u + JIM_FS_OPS - fs->op_head) % JIM_FS_OPS > mine % JIM_FS_OPS;
    if ((old && old->type != JIM_YAFFS_FILE) || newer) {
        op_finish(fs, op, OPS_CANCELLED);
        drop_object(fs, o);
        return newer ? 0 : -1;
    }
    op->state = OPS_QUEUED;
    if (old) {
        hide(fs, old);
        (void)cancel(fs, old);
    }
    show(fs, o);
    return 0;
}

JIM_COLD int jim_fs_write(jim_fs *fs, const char *path, const void *head, uint32_t head_bytes, const void *body,
                          uint32_t body_bytes)
{
    const uint32_t size = head_bytes + body_bytes;
    jim_fs_object *o = size < head_bytes ? 0 : write_open(fs, path, size);
    if (!o) {
        return -1;
    }
    const uint32_t at = fs->ops[o->op - 1u].at;
    copy(fs->ring + at, head, head_bytes);
    copy(fs->ring + at + head_bytes, body, body_bytes);
    return write_close(fs, o);
}

/* ---- a whole file handed over in parts (E306) ---- */

JIM_COLD int jim_fs_write_begin(jim_fs *fs, const char *path, uint32_t bytes)
{
    jim_fs_object *o = fs->fill ? 0 : write_open(fs, path, bytes);
    if (!o) {
        return -1;
    }
    fs->fill = 1;
    fs->fill_obj = slot_of(fs, o);
    fs->fill_bytes = 0;
    return bytes ? 0 : jim_fs_write_part(fs, 0, 0) < 0 ? -1 : 0;
}

JIM_COLD int jim_fs_write_part(jim_fs *fs, const void *data, uint32_t bytes)
{
    if (!fs->fill) {
        return -1;
    }
    jim_fs_object *o = &fs->objects[fs->fill_obj];
    if (fs->state != JIM_FS_READY || bytes > o->size - fs->fill_bytes) {
        jim_fs_write_abort(fs);
        return -1;
    }
    copy(fs->ring + fs->ops[o->op - 1u].at + fs->fill_bytes, data, bytes);
    fs->fill_bytes += bytes;
    if (fs->fill_bytes < o->size) {
        return 1;
    }
    fs->fill = 0;
    return write_close(fs, o);
}

JIM_COLD void jim_fs_write_abort(jim_fs *fs)
{
    if (!fs->fill) {
        return;
    }
    fs->fill = 0;
    jim_fs_object *o = &fs->objects[fs->fill_obj];
    op_finish(fs, &fs->ops[o->op - 1u], OPS_CANCELLED); /* never started: nothing of it is on the chip */
    drop_object(fs, o);
}

JIM_COLD int jim_fs_remove(jim_fs *fs, const char *path)
{
    jim_fs_object *o = fs->state == JIM_FS_READY ? lookup(fs, path) : 0;
    if (!o || o->id == JIM_YAFFS_ROOT || (o->flags & O_PROTECTED) || jim_fs_protected(path)) {
        return -1;
    }
    if (o->type == JIM_YAFFS_DIR) {
        for (uint32_t s = 0; s < JIM_FS_OBJECTS; s++) {
            const jim_fs_object *c = &fs->objects[s];
            if (((c->flags & O_VISIBLE) || (fs->fill && s == fs->fill_obj)) && c->parent == o->id && c != o) {
                return -1; /* not empty (E306: or a file being handed over is to go in it) */
            }
        }
    }
    if (cancel(fs, o)) {
        return 0;
    }
    if (fs->op_count >= JIM_FS_OPS) {
        return -1;
    }
    hide(fs, o);
    jim_fs_op *op = push(fs, OP_REMOVE, o, 0, 0, 1);
    o->flags |= O_PENDING;
    o->op = (uint16_t)((op - fs->ops) + 1);
    return 0;
}

JIM_COLD int jim_fs_mkdir(jim_fs *fs, const char *path)
{
    const jim_fs_object *had = fs->state == JIM_FS_READY ? lookup(fs, path) : 0;
    if (had) {
        return had->type == JIM_YAFFS_DIR ? 0 : -1;
    }
    const char *name;
    uint32_t n;
    if (fs->state != JIM_FS_READY || jim_fs_protected(path) || fs->op_count + 4u > JIM_FS_OPS || room_pages(fs) < 4u) {
        return -1;
    }
    jim_fs_object *dir = parent_of(fs, path, 1, &name, &n);
    if (!dir) {
        return -1;
    }
    jim_fs_object *o = create(fs, JIM_YAFFS_DIR, dir->id, name, n);
    if (!o) {
        return -1;
    }
    jim_fs_op *op = push(fs, OP_MKDIR, o, 0, 0, 1);
    o->op = (uint16_t)((op - fs->ops) + 1);
    show(fs, o);
    return 0;
}

JIM_COLD int jim_fs_rename(jim_fs *fs, const char *from, const char *to)
{
    if (fs->state != JIM_FS_READY || jim_fs_protected(from) || jim_fs_protected(to) || fs->op_count + 4u > JIM_FS_OPS ||
        room_pages(fs) < 4u) {
        return -1;
    }
    jim_fs_object *o = lookup(fs, from);
    if (!o || o->id == JIM_YAFFS_ROOT || (o->flags & (O_PROTECTED | O_PENDING | O_GROW)) || !(o->flags & O_LIVE) ||
        (o->type != JIM_YAFFS_FILE && o->type != JIM_YAFFS_DIR)) {
        return -1; /* (a write of it still queued: the caller waits for the queue first) */
    }
    const char *name;
    uint32_t n;
    jim_fs_object *dir = parent_of(fs, to, 1, &name, &n);
    if (!dir) {
        return -1;
    }
    for (const jim_fs_object *a = dir; a; a = a->id == JIM_YAFFS_ROOT ? 0 : find(fs, a->parent)) {
        if (a == o) {
            return -1; /* a directory into itself */
        }
    }
    jim_fs_object *x = lookup_in(fs, dir->id, name, n);
    if (x == o) {
        return 0;
    }
    if (x && (x->type != JIM_YAFFS_FILE || o->type != JIM_YAFFS_FILE || (x->flags & (O_PENDING | O_PROTECTED | O_GROW)))) {
        return -1; /* only a file replaces a file, and one with nothing queued */
    }
    hide(fs, o);
    if (set_name(fs, o, name, n)) {
        show(fs, o); /* the names are full: left as it was */
        return -1;
    }
    o->parent = dir->id;
    if (x) {
        hide(fs, x);
    }
    show(fs, o);
    jim_fs_op *op = push(fs, OP_RENAME, o, 0, 0, x ? 2u : 1u);
    o->flags |= O_PENDING;
    o->op = (uint16_t)((op - fs->ops) + 1);
    return 0;
}

JIM_COLD int jim_fs_list(jim_fs *fs, const char *dir, uint32_t index, char *name, uint32_t name_max, uint32_t *bytes,
                         int *is_dir)
{
    const jim_fs_object *d = fs->state == JIM_FS_READY ? lookup(fs, dir) : 0;
    if (!d || d->type != JIM_YAFFS_DIR) {
        return -1;
    }
    if (fs->list_dir != d->id || fs->list_gen != fs->gen) {
        uint32_t n = 0;
        for (uint32_t s = 0; s < JIM_FS_OBJECTS && n < JIM_FS_LIST_MAX; s++) {
            const jim_fs_object *o = &fs->objects[s];
            if ((o->flags & O_VISIBLE) && o->parent == d->id && o->id != JIM_YAFFS_ROOT) {
                fs->list[n++] = (uint16_t)s;
            }
        }
        for (uint32_t gap = n / 2u; gap; gap /= 2u) { /* by name, byte order */
            for (uint32_t i = gap; i < n; i++) {
                const uint16_t v = fs->list[i];
                const char *nv = name_of(fs, &fs->objects[v]);
                uint32_t j = i;
                for (; j >= gap && compare(name_of(fs, &fs->objects[fs->list[j - gap]]), nv) > 0; j -= gap) {
                    fs->list[j] = fs->list[j - gap];
                }
                fs->list[j] = v;
            }
        }
        fs->list_dir = d->id;
        fs->list_gen = fs->gen;
        fs->list_count = n;
    }
    if (index >= fs->list_count) {
        return -1;
    }
    const jim_fs_object *o = &fs->objects[fs->list[index]];
    const char *from = name_of(fs, o);
    uint32_t k = 0;
    for (; from[k] && k + 1u < name_max; k++) {
        name[k] = from[k];
    }
    if (name_max) {
        name[k] = 0;
    }
    if (bytes) {
        *bytes = o->type == JIM_YAFFS_FILE ? o->size : 0u;
    }
    if (is_dir) {
        *is_dir = o->type == JIM_YAFFS_DIR;
    }
    return 0;
}

JIM_COLD int32_t jim_fs_read(jim_fs *fs, const char *path, uint32_t offset, void *buf, uint32_t max)
{
    if (fs->state == JIM_FS_MOUNTING) {
        return -2;
    }
    jim_fs_object *o = fs->state == JIM_FS_READY ? lookup(fs, path) : 0;
    if (!o || o->type != JIM_YAFFS_FILE) {
        return -1;
    }
    if (offset >= o->size) {
        return 0;
    }
    const uint32_t end = o->size - offset < max ? o->size : offset + max;
    uint8_t *out = buf;
    if ((o->flags & O_PENDING) && o->op && fs->ops[o->op - 1u].kind == OP_WRITE) { /* still queued: from the queue */
        copy(out, fs->ring + fs->ops[o->op - 1u].at + offset, end - offset);
        return (int32_t)(end - offset);
    }
    for (uint32_t at = offset; at < end;) {
        const uint32_t chunk = at / PAGE + 1u, within = at % PAGE;
        const uint32_t take = PAGE - within < end - at ? PAGE - within : end - at;
        const uint32_t addr = map_get(fs, o, chunk);
        if (!addr) {
            fill(out, 0, take); /* a hole */
        } else {
            if (cache_load(fs, addr, within / 256u, (within + take - 1u) / 256u) ||
                fs->cache_tags.object != o->id || fs->cache_tags.chunk != chunk) {
                fs->cache_addr = 0;
                return -1; /* unreadable, or not the chunk the index says: never the wrong data */
            }
            const uint32_t bytes = fs->cache_tags.bytes, valid = within >= bytes ? 0u
                                                          : bytes - within < take ? bytes - within : take;
            copy(out, fs->cache + within, valid); /* E149: not a byte at a time */
            fill(out + valid, 0, take - valid);
        }
        out += take;
        at += take;
    }
    return (int32_t)(end - offset);
}

/* ---- streaming ---- */

JIM_COLD int jim_fs_stream_begin(jim_fs *fs, const char *path, uint32_t head_bytes)
{
    const char *name;
    uint32_t n;
    if (fs->state != JIM_FS_READY || fs->stream || head_bytes >= PAGE || jim_fs_protected(path) ||
        fs->op_count + 8u > JIM_FS_OPS || room_pages(fs) < 8u) {
        return -1;
    }
    jim_fs_object *dir = parent_of(fs, path, 1, &name, &n);
    const jim_fs_object *old = dir ? lookup_in(fs, dir->id, name, n) : 0;
    if (!dir || (old && old->type != JIM_YAFFS_FILE)) {
        return -1;
    }
    jim_fs_object *o = create(fs, JIM_YAFFS_FILE, dir->id, name, n);
    if (!o) {
        return -1;
    }
    o->flags |= O_GROW;
    (void)push(fs, OP_SOPEN, o, 0, 0, 1);
    fs->stream = 1;
    fs->stream_obj = slot_of(fs, o);
    fs->stream_head = head_bytes;
    fs->stream_fill = head_bytes;
    fill(fs->stream_page, 0, head_bytes); /* the header's place, written at the end */
    fs->stream_chunks = 0;
    fs->stream_total = 0;
    fs->stream_close = 0;
    return 0;
}

/* The full stream page out: chunk 1 held back (its header comes at the end), the rest queued. 0, or -1 (no room in
 * the queue now). */
JIM_COLD static int stream_flush(jim_fs *fs, uint32_t bytes)
{
    const uint32_t chunk = fs->stream_chunks + 1u;
    if (chunk == 1u) {
        copy(fs->stream_first, fs->stream_page, bytes);
    } else {
        uint32_t at;
        if (fs->op_count + 4u >= JIM_FS_OPS || ring_alloc(fs, bytes, &at)) {
            return -1;
        }
        copy(fs->ring + at, fs->stream_page, bytes);
        jim_fs_op *op = push(fs, OP_SPAGE, &fs->objects[fs->stream_obj], at, bytes, 1);
        op->chunk = chunk;
    }
    fs->stream_chunks = chunk;
    fs->stream_fill = 0;
    return 0;
}

JIM_COLD int32_t jim_fs_stream(jim_fs *fs, const void *data, uint32_t bytes)
{
    if (!fs->stream || fs->stream_close) {
        return -1;
    }
    if (room_pages(fs) <= 4u) {
        return -1; /* full: the end still has room to close the file */
    }
    const uint8_t *in = data;
    uint32_t taken = 0;
    for (uint32_t pages = 0; taken < bytes && pages < 2u;) {
        if (fs->stream_fill == PAGE) {
            if (stream_flush(fs, PAGE)) {
                break;
            }
            pages++;
        }
        const uint32_t room = PAGE - fs->stream_fill, n = bytes - taken < room ? bytes - taken : room;
        copy(fs->stream_page + fs->stream_fill, in + taken, n);
        fs->stream_fill += n;
        taken += n;
    }
    fs->stream_total += taken;
    return (int32_t)taken;
}

JIM_COLD int jim_fs_stream_end(jim_fs *fs, const void *head)
{
    if (!fs->stream) {
        return -1;
    }
    jim_fs_object *o = &fs->objects[fs->stream_obj];
    const uint32_t size = fs->stream_head + fs->stream_total;
    if (fs->stream_close == 0) { /* the last part */
        if (fs->stream_chunks && fs->stream_fill && stream_flush(fs, fs->stream_fill)) {
            return 1;
        }
        fs->stream_close = 1;
    }
    if (fs->stream_close == 1) { /* the first chunk, with the header, then the rename */
        uint8_t *first = fs->stream_chunks ? fs->stream_first : fs->stream_page;
        const uint32_t first_bytes = size < PAGE ? size : PAGE;
        uint32_t at = 0;
        if (fs->op_count + 3u > JIM_FS_OPS || ring_alloc(fs, first_bytes, &at)) {
            return 1;
        }
        copy(first, head, fs->stream_head);
        if (first_bytes) {
            copy(fs->ring + at, first, first_bytes);
            jim_fs_op *op = push(fs, OP_SPAGE, o, at, first_bytes, 1);
            op->chunk = 1;
        }
        jim_fs_op *close = push(fs, OP_SCLOSE, o, 0, 0, 3);
        close->chunk = size;
        o->op = (uint16_t)((close - fs->ops) + 1);
        fs->stream_close = 2;
        return 1;
    }
    if (o->flags & O_PENDING) {
        return fs->state == JIM_FS_READY ? 1 : -1;
    }
    fs->stream = 0;
    return (o->flags & O_VISIBLE) ? 0 : -1;
}

JIM_COLD void jim_fs_stream_abort(jim_fs *fs)
{
    if (!fs->stream) {
        return;
    }
    fs->stream = 0;
    jim_fs_object *o = &fs->objects[fs->stream_obj];
    int started = (o->flags & O_LIVE) != 0;
    for (uint32_t i = 0; i < fs->op_count; i++) {
        jim_fs_op *op = op_at(fs, i);
        if (op->obj == fs->stream_obj && op->state == OPS_QUEUED && op->kind != OP_REMOVE) {
            op_finish(fs, op, OPS_CANCELLED);
        } else if (op->obj == fs->stream_obj && op->state != OPS_CANCELLED) {
            started = 1;
        }
    }
    if (!started) {
        drop_object(fs, o);
        return;
    }
    jim_fs_op *op = push(fs, OP_REMOVE, o, 0, 0, 1);
    o->op = op ? (uint16_t)((op - fs->ops) + 1) : 0;
}

/* ---- what it knows ---- */

JIM_COLD void jim_fs_stats_of(const jim_fs *fs, jim_fs_stats *out)
{
    *out = fs->stats;
    out->pool_used = fs->pool_used;
    out->pool_max = fs->pool_max;
    out->live_pages = out->dead_pages = 0;
    for (uint32_t b = FIRST; b < BLOCKS; b++) {
        const jim_fs_block *k = &fs->blocks[b];
        if ((k->state & B_STATE) == B_USED || (k->state & B_STATE) == B_RETIRE) {
            const uint32_t usable = k->used > DATA_PAGES ? DATA_PAGES : k->used;
            out->live_pages += k->live;
            out->dead_pages += usable > k->live ? usable - k->live : 0u;
        }
    }
}

/* E308: the dead pages counted again only when a block's state, pages written or live pages changed since (every
 * such change clears space_ok): the count reads every block's record, 0.56 ms on the unit, and the storage's numbers
 * are asked several times a main-loop pass. */
JIM_COLD void jim_fs_space(jim_fs *fs, uint32_t *total, uint32_t *free_bytes, uint32_t *bad, uint32_t *reserve)
{
    if (!fs->space_ok) {
        jim_fs_stats s;
        jim_fs_stats_of(fs, &s);
        fs->space_dead = s.dead_pages;
        fs->space_ok = 1;
    }
    const jim_fs_stats *s = &fs->stats;
    const uint32_t block = PAGES * PAGE;
    *total = (BLOCKS - FIRST - s->blocks_bad) * block;
    *free_bytes = (s->blocks_free + s->blocks_checkpoint) * block + fs->space_dead * PAGE;
    *bad = s->blocks_bad * block;
    *reserve = JIM_YAFFS_RESERVE * block;
}

JIM_COLD uint32_t jim_fs_collect_all(jim_fs *fs)
{
    const uint32_t before = fs->stats.gc_erases;
    fs->gc_hard = 1;
    for (uint32_t guard = 0; guard < 10000000u && fs->state == JIM_FS_READY; guard++) {
        if (jim_fs_tick(fs) <= 0 && !fs->gc_block) {
            break;
        }
    }
    fs->gc_hard = 0;
    return fs->stats.gc_erases - before;
}
