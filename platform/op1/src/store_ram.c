/*
 * The unit's storage until its NAND storage is reviewed (ADR 0009; SAFETY.md S3, the owner's approval): files in
 * SDRAM, gone at restart. jim/hal.h's jim_hal_store_*. Main loop only (JIM_COLD: in SDRAM through the cache).
 *
 * Files sit back to back in `data`, in the order they were written; a table names them. Writing puts the new file at
 * the end and then swaps the table entry (the old one or the new, never half); removing or replacing slides the files
 * after it down (the core's copy: rare, main loop, and the panel's video has SDRAM priority, E103).
 */
#include "jim/hal.h"

#include "jim/gfx.h"
#include "jim/module.h"
#include "store_ram.h"
#ifdef JIM_YAFFS_STORE
#include "yaffs_store.h"
#endif

#define FILES JIM_OP1_STORE_FILES
#if defined(__bfin__)
#define IN_SDRAM __attribute__((section(".sdram")))
#else
#define IN_SDRAM /* tested on the host too (tests/test_store.c) */
#endif
#define PATH_MAX_LEN 96u

static uint8_t *data;
static uint32_t capacity, used;
static uint32_t generation; /* changes at every write and removal (M6: a snapshot is saved when it moves) */
struct entry {
    char path[PATH_MAX_LEN + 1u];
    uint32_t at, size;
    uint8_t live;
};
static struct entry files[FILES] IN_SDRAM; /* 14 KB, main loop only: not L1 (not loaded; init clears it) */

JIM_COLD void jim_op1_store_init(void *memory, uint32_t bytes)
{
    data = memory;
    capacity = bytes;
    used = 0;
    for (unsigned i = 0; i < FILES; i++) {
        files[i].live = 0;
    }
}

JIM_COLD static int same(const char *a, const char *b)
{
    return jim_str_equal(a, b);
}

JIM_COLD static int find(const char *path)
{
    for (unsigned i = 0; i < FILES; i++) {
        if (files[i].live && same(files[i].path, path)) {
            return (int)i;
        }
    }
    return -1;
}

/* The name of `path` if it is directly in `dir`, else null. */
JIM_COLD static const char *in_dir(const char *path, const char *dir)
{
    unsigned n = 0;
    while (dir[n] && path[n] == dir[n]) {
        n++;
    }
    if (dir[n] || path[n] != '/') {
        return 0;
    }
    for (const char *p = path + n + 1; *p; p++) {
        if (*p == '/') {
            return 0;
        }
    }
    return path + n + 1;
}

JIM_COLD static int before(const char *a, const char *b) /* name order, byte by byte */
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return (uint8_t)*a < (uint8_t)*b;
}

JIM_COLD int jim_hal_store_list(const char *dir, uint32_t index, char *name, uint32_t name_max, uint32_t *bytes)
{
    for (unsigned i = 0; i < FILES; i++) {
        const char *mine = files[i].live ? in_dir(files[i].path, dir) : 0;
        if (!mine) {
            continue;
        }
        uint32_t rank = 0; /* how many names in `dir` come before this one */
        for (unsigned j = 0; j < FILES; j++) {
            const char *other = j != i && files[j].live ? in_dir(files[j].path, dir) : 0;
            rank += other && before(other, mine);
        }
        if (rank == index) {
            jim_str_copy(name, name_max, mine);
            if (bytes) {
                *bytes = files[i].size;
            }
            return 0;
        }
    }
    return -1;
}

JIM_COLD int32_t jim_hal_store_read(const char *path, uint32_t offset, void *buf, uint32_t max)
{
    const int i = find(path);
    if (i < 0) {
#ifdef JIM_YAFFS_STORE
        return jim_op1_yaffs_store_read(path, offset, buf, max); /* a big file, in the stock area (ADR 0010) */
#else
        return -1;
#endif
    }
    if (offset >= files[i].size) {
        return 0;
    }
    const uint32_t n = files[i].size - offset < max ? files[i].size - offset : max;
    const uint8_t *from = data + files[i].at + offset;
    uint8_t *to = buf;
    for (uint32_t k = 0; k < n; k++) {
        to[k] = from[k];
    }
    return (int32_t)n;
}

/* Takes file i out: the files after it slide down over it. */
JIM_COLD static void drop(int i)
{
    const uint32_t at = files[i].at, size = files[i].size;
    files[i].live = 0;
    for (uint32_t k = at; k + size < used; k++) {
        data[k] = data[k + size];
    }
    used -= size;
    for (unsigned j = 0; j < FILES; j++) {
        if (files[j].live && files[j].at > at) {
            files[j].at -= size;
        }
    }
}

JIM_COLD int jim_hal_store_write(const char *path, const void *head, uint32_t head_bytes, const void *body,
                                 uint32_t body_bytes)
{
    unsigned n = 0;
    while (path[n]) {
        n++;
    }
    const uint32_t size = head_bytes + body_bytes;
    const int old = find(path);
    int slot = -1;
    for (unsigned i = 0; i < FILES && slot < 0; i++) {
        slot = files[i].live ? -1 : (int)i;
    }
    if (!data || n > PATH_MAX_LEN || slot < 0) {
        return -1;
    }
    if (used + size > capacity && old >= 0 && used - files[old].size + size <= capacity) {
        drop(old); /* only room without the old one: no longer atomic, but nothing half-written either */
    } else if (used + size > capacity) {
        return -1;
    }
    const uint8_t *h = head, *b = body;
    for (uint32_t k = 0; k < head_bytes && h != data + used; k++) { /* a restore's file is already in place */
        data[used + k] = h[k];
    }
    for (uint32_t k = 0; k < body_bytes; k++) {
        data[used + head_bytes + k] = b[k];
    }
    jim_str_copy(files[slot].path, PATH_MAX_LEN + 1u, path);
    files[slot].at = used;
    files[slot].size = size;
    used += size;
    const int still = find(path); /* the old entry, if it wasn't dropped above */
    files[slot].live = 1;
    if (still >= 0) {
        drop(still);
    }
    generation++;
    return 0;
}

JIM_COLD int jim_hal_store_remove(const char *path)
{
    const int i = find(path);
    if (i < 0) {
#ifdef JIM_YAFFS_STORE
        return jim_op1_yaffs_store_remove(path); /* a big file, in the stock area (ADR 0010) */
#else
        return -1;
#endif
    }
    drop(i);
    generation++;
    return 0;
}

JIM_COLD void jim_op1_store_parts(uint8_t **table, uint32_t *table_bytes, uint8_t **memory, uint32_t *bytes_used)
{
    *table = (uint8_t *)files;
    *table_bytes = sizeof files;
    *memory = data;
    *bytes_used = used;
}

JIM_COLD int jim_op1_store_loaded(uint32_t bytes_used)
{
    for (unsigned i = 0; i < FILES; i++) { /* the table as loaded must describe files inside what was loaded */
        if (files[i].live > 1u || (files[i].live && (files[i].at > bytes_used || files[i].size > bytes_used - files[i].at))) {
            jim_op1_store_init(data, capacity);
            return -1;
        }
    }
    used = bytes_used <= capacity ? bytes_used : 0u;
    return 0;
}

JIM_COLD uint32_t jim_op1_store_generation(void)
{
    return generation;
}

JIM_COLD int jim_op1_store_entry(unsigned i, const char **path, const uint8_t **bytes, uint32_t *size)
{
    if (i >= FILES || !files[i].live) {
        return -1;
    }
    *path = files[i].path;
    *bytes = data + files[i].at;
    *size = files[i].size;
    return 0;
}

/* The settings' storage page: this store's capacity and use; the stock area's part from yaffs_store.c (without it,
 * none: the store alone, kept in region A or in RAM). */
JIM_COLD int jim_hal_storage_info(jim_storage_info *out)
{
    if (!data) {
        return -1;
    }
#ifdef JIM_YAFFS_STORE
    jim_op1_yaffs_store_area(out);
#else
    out->area_bytes = out->free_bytes = out->reserve_bytes = out->stock_bytes = out->jimos_bytes = 0;
    out->bad_bytes = out->streamed_bytes = out->block_bytes = 0;
    out->stock_items = -1;
    out->ready = 1;
#endif
    out->simulated = 0;
    out->store_capacity = capacity;
    out->store_used = used;
    return 0;
}

JIM_COLD int jim_hal_storage_item(uint32_t index, char *name, uint32_t name_max, uint32_t *bytes)
{
#ifdef JIM_YAFFS_STORE
    return jim_op1_yaffs_store_item(index, name, name_max, bytes);
#else
    (void)index, (void)name, (void)name_max, (void)bytes;
    return -1;
#endif
}

JIM_COLD void jim_op1_store_free(uint8_t **at, uint32_t *bytes)
{
    *at = data + used;
    *bytes = capacity - used;
}

JIM_COLD int jim_op1_store_table_entry(const uint8_t *table, uint32_t table_bytes, unsigned i, const char **path,
                                       uint32_t *at, uint32_t *size)
{
    if (table_bytes != sizeof files || i >= FILES) {
        return -1;
    }
    const struct entry *e = (const struct entry *)(const void *)table + i;
    if (e->live != 1u || e->path[PATH_MAX_LEN] != 0) {
        return -1;
    }
    *path = e->path;
    *at = e->at;
    *size = e->size;
    return 0;
}

/* M7 (ADR 0010): a file written while it grows goes to the stock area (yaffs_store.c), outside this store; once it's
 * whole, any copy here is removed so reads find the new one. Without the stock area: no streaming. */
#ifdef JIM_YAFFS_STORE
static char streamed[PATH_MAX_LEN + 1u] IN_SDRAM;

JIM_COLD int jim_hal_store_stream_begin(const char *path, uint32_t head_bytes)
{
    jim_str_copy(streamed, sizeof streamed, path);
    return jim_op1_yaffs_store_stream_begin(path, head_bytes);
}

JIM_COLD int32_t jim_hal_store_stream(int handle, const void *piece, uint32_t bytes)
{
    return jim_op1_yaffs_store_stream(handle, piece, bytes);
}

JIM_COLD int jim_hal_store_stream_end(int handle, const void *head)
{
    const int r = jim_op1_yaffs_store_stream_end(handle, head);
    const int i = r == 0 ? find(streamed) : -1;
    if (i >= 0) { /* the old copy here would hide the new one */
        drop(i);
        generation++;
    }
    return r;
}
#else
JIM_COLD int jim_hal_store_stream_begin(const char *path, uint32_t head_bytes)
{
    (void)path, (void)head_bytes;
    return -1;
}

JIM_COLD int32_t jim_hal_store_stream(int handle, const void *piece, uint32_t bytes)
{
    (void)handle, (void)piece, (void)bytes;
    return -1;
}

JIM_COLD int jim_hal_store_stream_end(int handle, const void *head)
{
    (void)handle, (void)head;
    return -1;
}
#endif
