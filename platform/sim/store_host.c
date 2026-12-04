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

int jim_hal_store_stream(int handle, const void *body, uint32_t body_bytes)
{
    if (handle != 0 || !stream_file) {
        return -1;
    }
    if (body_bytes > stream_written) {
        const uint32_t n = body_bytes - stream_written;
        if (fwrite((const uint8_t *)body + stream_written, 1, n, stream_file) != n) {
            return -1;
        }
        stream_written = body_bytes;
    }
    return 0;
}

int jim_hal_store_stream_end(int handle, const void *head, const void *body, uint32_t body_bytes)
{
    char temp[1100];
    if (jim_hal_store_stream(handle, body, body_bytes)) {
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
