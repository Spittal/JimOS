/*
 * The simulator's storage (jim/hal.h's jim_hal_store_*, ADR 0009): files in a directory on this computer. Each session
 * starts with an empty one (a new temporary directory, removed at exit) so goldens never depend on an earlier run;
 * `--store DIR` uses DIR instead and keeps it. Paths come checked by the core (core/os/src/store.c).
 */
#define _GNU_SOURCE /* glibc, under -std=c17: mkstemp, mkdtemp, RTLD_NOLOAD (macOS shows them anyway) */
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
static uint32_t changes; /* jim_storage_info's: a file written or removed */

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

static int full(char *out, size_t max, const char *path)
{
    return root[0] && (size_t)snprintf(out, max, "%s/%s", root, path) < max ? 0 : -1;
}

static int by_name(const void *a, const void *b)
{
    return strcmp((const char *)a, (const char *)b);
}

int jim_hal_store_list(const char *dir, uint32_t index, char *name, uint32_t name_max, uint32_t *bytes, int *is_dir)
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
        char file[sizeof path + 1 + sizeof e->d_name]; /* GCC proves it holds the whole name */
        struct stat st;
        snprintf(file, sizeof file, "%s/%s", path, e->d_name);
        if (e->d_name[0] != '.' && !stat(file, &st) && (S_ISREG(st.st_mode) || S_ISDIR(st.st_mode)) &&
            strlen(e->d_name) < 64u) {
            snprintf(names[n++], 64, "%s", e->d_name);
        }
    }
    closedir(d);
    if (index >= n) {
        return -1;
    }
    qsort(names, n, sizeof names[0], by_name);
    snprintf(name, name_max, "%s", names[index]);
    char file[sizeof path + 1 + sizeof names[0]];
    struct stat st;
    snprintf(file, sizeof file, "%s/%s", path, names[index]);
    const int ok = !stat(file, &st);
    if (bytes) {
        *bytes = ok && S_ISREG(st.st_mode) ? (uint32_t)st.st_size : 0u;
    }
    if (is_dir) {
        *is_dir = ok && S_ISDIR(st.st_mode);
    }
    return 0;
}

/* E303: a storage in trouble (the session's "store slow MS", "store fail"): slow, a read or a write is taken only
 * every `slow_ms` (a read answers "not now", a write is refused, as the unit's with its queue full); failing, none
 * is. For what must never wait for the storage (the tape's sound). */
static uint32_t slow_ms, last_taken_ms;
static int failing;

void jim_sim_store_trouble(uint32_t slow, int fail)
{
    slow_ms = slow;
    failing = fail;
}

/* 0: carried out now. -1: failing. -2: not now. */
static int trouble(void)
{
    if (failing) {
        return -1;
    }
    if (slow_ms) {
        const uint32_t now = jim_sim_now_ms();
        if (now - last_taken_ms < slow_ms) {
            return -2;
        }
        last_taken_ms = now;
    }
    return 0;
}

int32_t jim_hal_store_read(const char *path, uint32_t offset, void *buf, uint32_t max)
{
    char file[1024];
    const int t = trouble();
    if (t) {
        return t;
    }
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
    if (jim_hal_store_protected(path) || full(file, sizeof file, path) || trouble()) {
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
    changes++;
    return 0;
}

/* E306: a whole file in parts: gathered here, written when it is all there. The trouble a session sets ("store
 * slow", "store fail") is met at the begin, as the unit's refusals are. */
static struct {
    char path[512];
    uint8_t *data;
    uint32_t bytes, have;
} parts;

int jim_hal_store_write_begin(const char *path, uint32_t bytes)
{
    char file[1024];
    if (parts.data || strlen(path) >= sizeof parts.path || jim_hal_store_protected(path) ||
        full(file, sizeof file, path) || trouble()) {
        return -1;
    }
    parts.data = malloc(bytes ? bytes : 1u);
    if (!parts.data) {
        return -1;
    }
    strcpy(parts.path, path);
    parts.bytes = bytes;
    parts.have = 0;
    return bytes ? 0 : jim_hal_store_write_part(0, 0) < 0 ? -1 : 0; /* (whole at once) */
}

int32_t jim_hal_store_write_part(const void *data, uint32_t bytes)
{
    if (!parts.data || bytes > parts.bytes - parts.have) {
        jim_hal_store_write_abort();
        return -1;
    }
    if (bytes) { /* all of it at once: the copy costs the simulator nothing, and its passes are few (33 ms) */
        memcpy(parts.data + parts.have, data, bytes);
    }
    parts.have += bytes;
    if (parts.have < parts.bytes) {
        return (int32_t)bytes;
    }
    const uint32_t was_slow = slow_ms; /* the begin met the trouble: the whole of it lands */
    const int was_failing = failing;
    slow_ms = 0;
    failing = 0;
    const int r = jim_hal_store_write(parts.path, parts.data, parts.bytes, 0, 0);
    slow_ms = was_slow;
    failing = was_failing;
    jim_hal_store_write_abort();
    return r < 0 ? -1 : (int32_t)bytes;
}

void jim_hal_store_write_abort(void)
{
    free(parts.data);
    parts.data = 0;
}

int jim_hal_store_remove(const char *path)
{
    char file[1024];
    if (jim_hal_store_protected(path) || full(file, sizeof file, path)) {
        return -1;
    }
    struct stat st;
    if (stat(file, &st) || (S_ISDIR(st.st_mode) ? rmdir(file) : unlink(file))) {
        return -1;
    }
    changes++;
    return 0; /* a directory: if empty */
}

/* TE-BOOT's files, as on the unit (ADR 0011): never written or removed. */
int jim_hal_store_protected(const char *path)
{
    while (*path == '/') {
        path++;
    }
    return !strcmp(path, "OP1_vdk.ldr") || !strcmp(path, "samsung.dat");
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
    changes++;
    return 0;
}

void jim_hal_store_stream_abort(int handle)
{
    char temp[1100];
    if (handle != 0 || !stream_file) {
        return;
    }
    fclose(stream_file);
    stream_file = 0;
    snprintf(temp, sizeof temp, "%s.writing", stream_path);
    unlink(temp); /* the old file stays */
}

/* The storage's numbers, plausible and marked made up: the unit's area (E119: blocks 132-4095 of 128 KB, 268 retired),
 * what this directory holds used, the reserve of 32 blocks. Being read for the first 600 ms, as a unit mounts. */
static uint64_t tree_bytes(const char *path, int top)
{
    struct stat st;
    if (stat(path, &st)) {
        return 0;
    }
    if (S_ISREG(st.st_mode)) {
        return (uint64_t)st.st_size;
    }
    DIR *d = S_ISDIR(st.st_mode) ? opendir(path) : 0;
    uint64_t n = 0;
    struct dirent *e;
    while (d && (e = readdir(d))) {
        /* ADR 0018: the modules folder and the seed record left out: the simulator's module files are host libraries,
         * five times the unit's (2.3 MB against 431 KB), and these numbers are made up anyway */
        if (e->d_name[0] == '.' || (top && (!strcmp(e->d_name, "modules") || !strcmp(e->d_name, "system")))) {
            continue;
        }
        char sub[1100];
        snprintf(sub, sizeof sub, "%s/%s", path, e->d_name);
        n += tree_bytes(sub, 0);
    }
    if (d) {
        closedir(d);
    }
    return n;
}

int jim_hal_storage_info(jim_storage_info *out)
{
    if (!root[0]) {
        return -1;
    }
    const uint32_t block = 128u * 1024u, bad = 268u, total = (4096u - 132u - bad) * block;
    static uint64_t counted; /* the walk again only when something changed (the modules tick asks every pass) */
    static uint32_t counted_at = 0xFFFFFFFFu;
    if (counted_at != changes || stream_file) {
        counted = tree_bytes(root, 1);
        counted_at = stream_file ? 0xFFFFFFFFu : changes;
    }
    const uint64_t used = counted + 350u * 1024u * 1024u; /* as a unit's: its content and old copies */
    out->total_bytes = total;
    out->free_bytes = used >= total ? 0u : total - (uint32_t)used;
    out->bad_bytes = bad * block;
    out->reserve_bytes = 32u * block;
    out->ready = jim_sim_now_ms() >= 600u;
    out->simulated = 1;
    out->changes = changes;
    return 0;
}

/* Disk mode (jim/hal.h): no USB here. Started, it waits for a computer that never comes; left, there is nothing to
 * save. Writes go on (the simulator's directory isn't shown to anyone). */
static int disk_state = JIM_DISK_MODE_OFF;

int jim_hal_disk_mode(int on)
{
    disk_state = on ? JIM_DISK_MODE_ON : JIM_DISK_MODE_OFF;
    return 0;
}

void jim_hal_disk_info(jim_disk_info *out)
{
    memset(out, 0, sizeof *out);
    out->state = disk_state;
    out->room_kb = 100u * 1024u;
}
