/* A module's own folder on the storage (modstore.c; the storage service, ADR 0020 section 2, E270): data/<module id>/,
 * reached only by file name, through the core's store (ADR 0011). Private to the core: services.c gives modules the
 * service's tables and checks who may ask; this does the files. Main loop only. */
#ifndef JIM_OS_MODSTORE_H
#define JIM_OS_MODSTORE_H

#include <stdint.h>

#include "jim/module.h"

#define JIM_MODSTORE_DIR "data"

/* Each as jim_storage_service's request of that name (jim/module.h), for the module of `id`: the answer (0, a count
 * of bytes, or a negative JIM_STORAGE_* code). `status`: the service's state of that module; list, write and remove
 * bring its `used`, `files` and `free_bytes` up to date. None touches `done` or
 * `result`: the caller's. An id that can't be a folder's name (jim_modstore_id_ok) is JIM_STORAGE_REFUSED. */
int32_t jim_modstore_list(const char *id, uint32_t index, jim_storage_entry *out, jim_storage_status *status);
int32_t jim_modstore_read(const char *id, const char *name, uint32_t offset, void *into, uint32_t max);
int32_t jim_modstore_write(const char *id, const char *name, const void *data, uint32_t bytes,
                           jim_storage_status *status);
int32_t jim_modstore_remove(const char *id, const char *name, jim_storage_status *status);
/* Issue #78: the file of `id`'s folder written as it grows (jim_storage_service's open, append, close): one at a time
 * in all JimOS. `close` with `head` null drops it. `jim_modstore_drop`: the open one dropped, whoever's (its module
 * unloaded). */
int32_t jim_modstore_open(const char *id, const char *name, uint32_t head_bytes);
int32_t jim_modstore_append(const void *data, uint32_t bytes);
int32_t jim_modstore_close(const char *id, const void *head, jim_storage_status *status);
uint32_t jim_modstore_head_bytes(void); /* the open file's header's bytes (0: none open) */
void jim_modstore_drop(void);
/* 1 if `id` may name a folder: 1 to 64 characters of a-z, 0-9, '.', '_' and '-', not starting with '.'. */
int jim_modstore_id_ok(const char *id);

#endif
