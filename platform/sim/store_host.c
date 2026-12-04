/*
 * The simulator's storage (jim/hal.h's jim_hal_store_*, ADR 0009): files in a directory on this computer. Each session
 * starts with an empty one (a new temporary directory, removed at exit) so goldens never depend on an earlier run;
 * `--store DIR` uses DIR instead and keeps it. Paths come checked by the core (core/os/src/store.c).
 */
#include "store_host.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "jim/hal.h"

static char root[512];
static int temporary;

static void remove_tree(const char *path)
{
    DIR *d = opendir(path);
    if (d) {
        struct dirent *e;
        while ((e = readdir(d))) {
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) {
                continue;
            }
            char sub[1024];
            snprintf(sub, sizeof sub, "%s/%s", path, e->d_name);
            remove_tree(sub);
        }
        closedir(d);
        rmdir(path);
    } else {
        unlink(path);
    }
}

static void cleanup(void)
{
    if (temporary && root[0]) {
        remove_tree(root);
    }
}

int jim_sim_store_open(const char *dir)
{
    if (dir) {
        snprintf(root, sizeof root, "%s", dir);
        mkdir(root, 0755);
        return 0;
    }
    const char *tmp = getenv("TMPDIR");
    snprintf(root, sizeof root, "%s/jimos-store-XXXXXX", tmp && tmp[0] ? tmp : "/tmp");
    if (!mkdtemp(root)) {
        root[0] = 0;
        return -1;
    }
    temporary = 1;
    atexit(cleanup);
    return 0;
}

const char *jim_sim_store_root(void)
{
    return root;
}

static int full(char *out, size_t max, const char *path)
{
    return root[0] && (size_t)snprintf(out, max, "%s/%s", root, path) < max ? 0 : -1;
}

static int by_name(const void *a, const void *b)
{
    return strcmp((const char *)a, (const char *)b);
}

int jim_hal_store_list(const char *dir, uint32_t index, char *name, uint32_t name_max, uint32_t *bytes)
{
    char path[1024];
    if (full(path, sizeof path, dir)) {
        return -1;
    }
    DIR *d = opendir(path);
    if (!d) {
        return -1;
    }
    static char names[512][64];
    unsigned n = 0;
    struct dirent *e;
    while ((e = readdir(d)) && n < 512u) {
        char file[1100];
        struct stat st;
        snprintf(file, sizeof file, "%s/%s", path, e->d_name);
        if (e->d_name[0] != '.' && !stat(file, &st) && S_ISREG(st.st_mode) && strlen(e->d_name) < 64u) {
            snprintf(names[n++], 64, "%s", e->d_name);
        }
    }
    closedir(d);
    if (index >= n) {
        return -1;
    }
    qsort(names, n, sizeof names[0], by_name);
    snprintf(name, name_max, "%s", names[index]);
    if (bytes) {
        char file[1100];
        struct stat st;
        snprintf(file, sizeof file, "%s/%s", path, names[index]);
        *bytes = stat(file, &st) ? 0u : (uint32_t)st.st_size;
    }
    return 0;
}

int32_t jim_hal_store_read(const char *path, uint32_t offset, void *buf, uint32_t max)
{
    char file[1024];
    FILE *f = full(file, sizeof file, path) ? 0 : fopen(file, "rb");
    if (!f) {
        return -1;
    }
    size_t got = 0;
    if (!fseek(f, (long)offset, SEEK_SET)) {
        got = fread(buf, 1, max, f);
    }
    fclose(f);
    return (int32_t)got;
}

static int make_dirs(char *file)
{
    for (char *p = file + strlen(root) + 1; *p; p++) {
        if (*p == '/') {
            *p = 0;
            mkdir(file, 0755);
            *p = '/';
        }
    }
    return 0;
}

int jim_hal_store_write(const char *path, const void *head, uint32_t head_bytes, const void *body,
                        uint32_t body_bytes)
{
    char file[1024], temp[1100];
    if (full(file, sizeof file, path)) {
        return -1;
    }
    make_dirs(file);
    snprintf(temp, sizeof temp, "%s.writing", file);
    FILE *f = fopen(temp, "wb");
    if (!f) {
        return -1;
    }
    const int ok = (!head_bytes || fwrite(head, 1, head_bytes, f) == head_bytes) &&
                   (!body_bytes || fwrite(body, 1, body_bytes, f) == body_bytes);
    if (fclose(f) || !ok || rename(temp, file)) { /* atomic: the old file or the new */
        unlink(temp);
        return -1;
    }
    return 0;
}

int jim_hal_store_remove(const char *path)
{
    char file[1024];
    return full(file, sizeof file, path) || unlink(file) ? -1 : 0;
}

/* M7: a file written while it grows (jim/hal.h): into "PATH.writing", the header's room first; at the end the rest,
 * the header over its room, then renamed into place (the old file until then). */
static FILE *stream_file;
static char stream_path[1024];
static uint32_t stream_head, stream_written;

int jim_hal_store_stream_begin(const char *path, uint32_t head_bytes)
{
    char temp[1100];
    if (stream_file || full(stream_path, sizeof stream_path, path)) {
        return -1;
    }
    make_dirs(stream_path);
    snprintf(temp, sizeof temp, "%s.writing", stream_path);
    stream_file = fopen(temp, "wb");
    if (!stream_file) {
        return -1;
    }
    stream_head = head_bytes;
    stream_written = 0;
    for (uint32_t i = 0; i < head_bytes; i++) {
        fputc(0, stream_file);
    }
    return 0;
}

int32_t jim_hal_store_stream(int handle, const void *data, uint32_t bytes)
{
    if (handle != 0 || !stream_file) {
        return -1;
    }
    if (bytes && fwrite(data, 1, bytes, stream_file) != bytes) {
        return -1;
    }
    stream_written += bytes;
    return (int32_t)bytes;
}

int jim_hal_store_stream_end(int handle, const void *head)
{
    char temp[1100];
    if (handle != 0 || !stream_file) {
        return -1;
    }
    snprintf(temp, sizeof temp, "%s.writing", stream_path);
    const int ok = fseek(stream_file, 0, SEEK_SET) == 0 && fwrite(head, 1, stream_head, stream_file) == stream_head;
    const int closed = fclose(stream_file) == 0;
    stream_file = 0;
    if (!ok || !closed || rename(temp, stream_path)) {
        unlink(temp);
        return -1;
    }
    return 0;
}

/* The bytes of the files under `path` (a file or a directory), the top directory `skip` left out; `blocks` counts
 * each file in whole `block`s. */
static uint64_t tree_bytes(const char *path, const char *skip, uint32_t block, uint32_t *blocks)
{
    struct stat st;
    if (stat(path, &st)) {
        return 0;
    }
    if (S_ISREG(st.st_mode)) {
        *blocks += (uint32_t)(((uint64_t)st.st_size + block - 1u) / block);
        return (uint64_t)st.st_size;
    }
    DIR *d = S_ISDIR(st.st_mode) ? opendir(path) : 0;
    uint64_t n = 0;
    struct dirent *e;
    while (d && (e = readdir(d))) {
        if (e->d_name[0] == '.' || (skip && !strcmp(e->d_name, skip))) {
            continue;
        }
        char sub[1100];
        snprintf(sub, sizeof sub, "%s/%s", path, e->d_name);
        n += tree_bytes(sub, 0, block, blocks);
    }
    if (d) {
        closedir(d);
    }
    return n;
}

/* The settings' storage page: plausible numbers, marked as made up. The stock area as on a unit (E119: blocks
 * 132-4095 of 128 KB, about 3,140 of them the stock firmware's, 268 retired); JimOS's part from this directory: the
 * small-file store (6 MB, as the unit's) holding everything but the album, which the unit keeps as a big file (but
 * lists here: jim_hal_store_list sees it); the store's snapshot and each big file in whole blocks. Being read for the
 * first 600 ms, as a unit mounts its area. */
int jim_hal_storage_info(jim_storage_info *out)
{
    if (!root[0]) {
        return -1;
    }
    const uint32_t block = 128u * 1024u, area = 4096u - 132u, stock = 3141u, bad = 268u, reserve = 32u;
    uint32_t ignored = 0, album_blocks = 0;
    char album[1024];
    const uint64_t store = tree_bytes(root, "album", block, &ignored);
    if (!full(album, sizeof album, "album")) {
        (void)tree_bytes(album, 0, block, &album_blocks);
    }
    uint32_t jimos = (uint32_t)((store + block - 1u) / block) + album_blocks;
    jimos = jimos > area - stock - bad ? area - stock - bad : jimos;
    out->area_bytes = area * block;
    out->block_bytes = block;
    out->stock_bytes = stock * block;
    out->bad_bytes = bad * block;
    out->jimos_bytes = jimos * block;
    out->free_bytes = (area - stock - bad - jimos) * block;
    out->reserve_bytes = reserve * block;
    out->store_capacity = 6u << 20;
    out->store_used = store > out->store_capacity ? out->store_capacity : (uint32_t)store;
    out->streamed_bytes = 0;
    out->stock_items = 5;
    out->ready = jim_sim_now_ms() >= 600u;
    out->simulated = 1;
    return 0;
}

/* The stock firmware's items as a unit's root lists them (E119), with made-up sizes. */
int jim_hal_storage_item(uint32_t index, char *name, uint32_t name_max, uint32_t *bytes)
{
    static const struct {
        const char *name;
        uint32_t bytes;
    } items[] = { { "OP1_vdk.ldr", 2202009u }, { "cmel_gamma.dat", 1024u }, { "content", 346240000u },
                  { "mod", 12582912u },        { "user", 0u } };
    if (index >= sizeof items / sizeof items[0] || jim_sim_now_ms() < 600u) {
        return -1;
    }
    snprintf(name, name_max, "%s", items[index].name);
    *bytes = items[index].bytes;
    return 0;
}
