/* A module's own folder on the storage (modstore.h; the storage service, ADR 0020 section 2, E270).
 *
 * Every path this builds is "data/<id>/<name>": the id checked here (one folder's name: no '/', no leading '.'), the
 * name by the store's own rule for a file name (jim_store_name_ok: a-z, 0-9, space, '.', '_', '-', at most 24, not
 * starting with '.'), so nothing a module passes can name a file outside its folder: not "..", not a path, not
 * another module's folder, nothing of system/. The files go through the platform's storage calls (jim/hal.h),
 * which refuse TE-BOOT's files whatever the path (SAFETY.md S3). Main loop only: JIM_COLD. */
#include "modstore.h"

#include "jim/gfx.h"
#include "jim/hal.h"
#include "jim/store.h"

#define ID_MAX 64u

_Static_assert(sizeof(JIM_MODSTORE_DIR) + ID_MAX + 1u + JIM_STORAGE_NAME_MAX <= JIM_STORE_PATH_MAX + 1u,
               "data/<id>/<name> fits a path");
_Static_assert(JIM_STORAGE_NAME_MAX == JIM_STORE_NAME_MAX, "a module's file name is the store's");

#include "sdram.h"

/* The path being worked on: one at a time (main loop only), kept off the caller's stack (a privileged module's
 * request runs on its callback's). */
static char path[JIM_STORE_PATH_MAX + 1u] MAIN_LOOP_DATA;

JIM_COLD int jim_modstore_id_ok(const char *id)
{
    if (!id || !id[0] || id[0] == '.') {
        return 0;
    }
    unsigned n = 0;
    for (; id[n]; n++) {
        const char c = id[n];
        if (n >= ID_MAX || !((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-')) {
            return 0;
        }
    }
    return 1;
}

/* 0 with the storage usable now, or the code. */
JIM_COLD static int32_t usable(void)
{
    jim_storage_info info;
    if (jim_hal_storage_info(&info) != 0) {
        return JIM_STORAGE_FAILED; /* no storage on this platform */
    }
    jim_disk_info disk;
    jim_hal_disk_info(&disk);
    return info.ready && disk.state == JIM_DISK_MODE_OFF ? 0 : JIM_STORAGE_NOT_READY;
}

/* `path`: the folder of `id`, and with `name` its file. 0, or the code. */
JIM_COLD static int32_t path_of(const char *id, const char *name)
{
    if (!jim_modstore_id_ok(id)) {
        return JIM_STORAGE_REFUSED;
    }
    if (name && !jim_store_name_ok(name)) {
        return JIM_STORAGE_BAD_NAME;
    }
    jim_str_copy(path, (int)sizeof path, JIM_MODSTORE_DIR "/");
    jim_str_append(path, (int)sizeof path, id);
    if (name) {
        jim_str_append(path, (int)sizeof path, "/");
        jim_str_append(path, (int)sizeof path, name);
    }
    return 0;
}

/* `path`: the file `name` of `id`'s folder; a missing name is no file's. */
JIM_COLD static int32_t file_of(const char *id, const char *name)
{
    return name ? path_of(id, name) : jim_modstore_id_ok(id) ? JIM_STORAGE_BAD_NAME : JIM_STORAGE_REFUSED;
}

/* What the folder in `path` holds: every file's bytes (whatever its name: the owner's too) and how many; and the
 * size of the one called `name`, or -1 if there is none. */
JIM_COLD static void usage(const char *name, uint32_t *used, uint32_t *files, int32_t *named)
{
    char entry[JIM_STORE_NAME_MAX + 2u];
    uint32_t size = 0;
    int is_dir = 0;
    *used = *files = 0;
    *named = -1;
    for (uint32_t i = 0; i < 4096u && jim_hal_store_list(path, i, entry, sizeof entry, &size, &is_dir) == 0; i++) {
        if (is_dir) {
            continue;
        }
        *used = *used + size < *used ? 0xFFFFFFFFu : *used + size;
        *files += 1u;
        if (name && jim_str_equal(entry, name)) {
            *named = (int32_t)(size > 0x7FFFFFFFu ? 0x7FFFFFFFu : size);
        }
    }
}

JIM_COLD static void count(const char *id, jim_storage_status *status)
{
    int32_t named;
    if (status && path_of(id, 0) == 0) {
        usage(0, &status->used, &status->files, &named);
        jim_storage_info info;
        status->free_bytes = jim_hal_storage_info(&info) == 0 && info.ready ? info.free_bytes : 0u;
    }
}

JIM_COLD int32_t jim_modstore_list(const char *id, uint32_t index, jim_storage_entry *out, jim_storage_status *status)
{
    int32_t r = path_of(id, 0);
    r = r ? r : usable();
    if (r || !out) {
        return r ? r : JIM_STORAGE_REFUSED;
    }
    count(id, status);
    char entry[JIM_STORE_NAME_MAX + 2u];
    uint32_t size = 0;
    int is_dir = 0;
    for (uint32_t i = 0; i < 4096u && jim_hal_store_list(path, i, entry, sizeof entry, &size, &is_dir) == 0; i++) {
        if (is_dir || !jim_store_name_ok(entry)) {
            continue; /* a folder, or a name a module couldn't ask for: not shown */
        }
        if (index-- == 0u) {
            jim_str_copy(out->name, (int)sizeof out->name, entry);
            out->padding[0] = out->padding[1] = out->padding[2] = 0;
            out->bytes = size;
            return 0;
        }
    }
    return JIM_STORAGE_NO_FILE;
}

JIM_COLD int32_t jim_modstore_read(const char *id, const char *name, uint32_t offset, void *into, uint32_t max)
{
    int32_t r = file_of(id, name);
    r = r ? r : usable();
    if (r || !into) {
        return r ? r : JIM_STORAGE_REFUSED;
    }
    const int32_t n = jim_hal_store_read(path, offset, into, max < JIM_STORAGE_READ_MAX ? max : JIM_STORAGE_READ_MAX);
    return n >= 0 ? n : n == -2 ? JIM_STORAGE_NOT_READY : JIM_STORAGE_NO_FILE;
}

JIM_COLD int32_t jim_modstore_write(const char *id, const char *name, const void *data, uint32_t bytes,
                                    jim_storage_status *status)
{
    int32_t r = file_of(id, name);
    r = r ? r : usable();
    if (r || (!data && bytes)) {
        return r ? r : JIM_STORAGE_REFUSED;
    }
    /* E276 (the owner, 2026-12-09): no limit of JimOS's on a file's size, the folder's or its count of files. What
     * the store can't take (no room on the drive, or in its queue for a file that large) is its refusal. */
    (void)path_of(id, name);
    r = jim_store_write_path(path, data, bytes) == 0 ? 0 : JIM_STORAGE_FAILED;
    count(id, status);
    return r;
}

JIM_COLD int32_t jim_modstore_remove(const char *id, const char *name, jim_storage_status *status)
{
    int32_t r = file_of(id, name);
    r = r ? r : usable();
    if (r) {
        return r;
    }
    uint32_t used, files;
    int32_t old;
    (void)path_of(id, 0);
    usage(name, &used, &files, &old);
    if (old < 0) {
        return JIM_STORAGE_NO_FILE; /* no such file (a folder of that name is not the module's to remove) */
    }
    (void)path_of(id, name);
    r = jim_store_remove_path(path) == 0 ? 0 : JIM_STORAGE_FAILED;
    count(id, status);
    return r;
}

/* ---- issue #78: a file written as it grows, through the platform's stream (jim/hal.h): one at a time ---- */

static struct {
    uint8_t open;
    uint32_t head;
} grow MAIN_LOOP_DATA;

JIM_COLD int32_t jim_modstore_open(const char *id, const char *name, uint32_t head_bytes)
{
    int32_t r = file_of(id, name);
    r = r ? r : usable();
    if (r) {
        return r;
    }
    if (head_bytes > JIM_STORAGE_HEAD_MAX) {
        return JIM_STORAGE_REFUSED;
    }
    if (grow.open || jim_hal_store_stream_begin(path, head_bytes) != 0) {
        return JIM_STORAGE_BUSY; /* this one's, or another (the album's, a push from a computer) */
    }
    grow.open = 1;
    grow.head = head_bytes;
    return 0;
}

/* As much as the platform takes now, up to JIM_STORAGE_READ_MAX: it copies a few pages a call, and says 0 when its
 * queue is full. */
JIM_COLD int32_t jim_modstore_append(const void *data, uint32_t bytes)
{
    if (!grow.open || !data) {
        return JIM_STORAGE_REFUSED;
    }
    const uint8_t *d = data;
    uint32_t taken = 0;
    bytes = bytes < JIM_STORAGE_READ_MAX ? bytes : JIM_STORAGE_READ_MAX;
    while (taken < bytes) {
        const int32_t n = jim_hal_store_stream(0, d + taken, bytes - taken);
        if (n < 0) {
            return JIM_STORAGE_FAILED;
        }
        if (n == 0) {
            break;
        }
        taken += (uint32_t)n;
    }
    return (int32_t)taken;
}

JIM_COLD int32_t jim_modstore_close(const char *id, const void *head, jim_storage_status *status)
{
    if (!grow.open) {
        return JIM_STORAGE_REFUSED;
    }
    if (!head) {
        jim_modstore_drop();
        return 0;
    }
    const int r = jim_hal_store_stream_end(0, head);
    if (r == 1) {
        return 1; /* not done yet: asked again */
    }
    grow.open = 0;
    grow.head = 0;
    count(id, status);
    return r == 0 ? 0 : JIM_STORAGE_FAILED;
}

JIM_COLD uint32_t jim_modstore_head_bytes(void)
{
    return grow.open ? grow.head : 0u;
}

JIM_COLD void jim_modstore_drop(void)
{
    if (grow.open) {
        jim_hal_store_stream_abort(0);
    }
    grow.open = 0;
    grow.head = 0;
}
