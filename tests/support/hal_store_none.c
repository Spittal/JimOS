/* jim/hal.h's storage for tests with their own minimal HAL: there is none (every call fails), as on a platform
 * without storage. ADR 0009. */
#include "jim/hal.h"

int jim_hal_store_list(const char *dir, uint32_t index, char *name, uint32_t name_max, uint32_t *bytes)
{
    (void)dir;
    (void)index;
    (void)name;
    (void)name_max;
    (void)bytes;
    return -1;
}

int32_t jim_hal_store_read(const char *path, uint32_t offset, void *buf, uint32_t max)
{
    (void)path;
    (void)offset;
    (void)buf;
    (void)max;
    return -1;
}

int jim_hal_store_write(const char *path, const void *head, uint32_t head_bytes, const void *body,
                        uint32_t body_bytes)
{
    (void)path;
    (void)head;
    (void)head_bytes;
    (void)body;
    (void)body_bytes;
    return -1;
}

int jim_hal_store_remove(const char *path)
{
    (void)path;
    return -1;
}

/* M7: no streaming here: files are written whole */
int jim_hal_store_stream_begin(const char *path, uint32_t head_bytes)
{
    (void)path, (void)head_bytes;
    return -1;
}

int jim_hal_store_stream(int handle, const void *body, uint32_t body_bytes)
{
    (void)handle, (void)body, (void)body_bytes;
    return -1;
}

int jim_hal_store_stream_end(int handle, const void *head, const void *body, uint32_t body_bytes)
{
    (void)handle, (void)head, (void)body, (void)body_bytes;
    return -1;
}
