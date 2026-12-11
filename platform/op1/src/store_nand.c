/* The unit's storage over JimOS's filesystem on the NAND (store_nand.h, ADR 0011). */
#include "store_nand.h"
#include "store_usb.h"

#include "jim/hal.h"
#include "jim/module.h"

#if defined(__bfin__)
#define IN_SDRAM __attribute__((section(".sdram"))) /* main loop only; L1 data is full */
#else
#define IN_SDRAM
#endif

static jim_fs fs IN_SDRAM;
static int started, frozen;

JIM_COLD void jim_op1_store_freeze(int on)
{
    frozen = on;
}

JIM_COLD int jim_op1_store_begin(jim_fs_flash flash, void *index, uint32_t index_bytes, void *queue,
                                 uint32_t queue_bytes)
{
    started = jim_fs_begin(&fs, flash, index, index_bytes, queue, queue_bytes) == 0;
    return started ? 0 : -1;
}

JIM_COLD int jim_op1_store_tick(void)
{
    return started ? jim_fs_tick(&fs) : -1;
}

JIM_COLD jim_fs *jim_op1_store_fs(void)
{
    return &fs;
}

JIM_COLD int jim_hal_store_list(const char *dir, uint32_t index, char *name, uint32_t name_max, uint32_t *bytes,
                                int *is_dir)
{
    return started ? jim_fs_list(&fs, dir, index, name, name_max, bytes, is_dir) : -1;
}

JIM_COLD int32_t jim_hal_store_read(const char *path, uint32_t offset, void *buf, uint32_t max)
{
    return started ? jim_fs_read(&fs, path, offset, buf, max) : -1;
}

JIM_COLD int jim_hal_store_write(const char *path, const void *head, uint32_t head_bytes, const void *body,
                                 uint32_t body_bytes)
{
    return started && !frozen ? jim_fs_write(&fs, path, head, head_bytes, body, body_bytes) : -1;
}

JIM_COLD int jim_hal_store_write_begin(const char *path, uint32_t bytes)
{
    return started && !frozen ? jim_fs_write_begin(&fs, path, bytes) : -1;
}

/* E306: a part is at most PART bytes: the copy into the queue is about 15 MB/s on the unit beside a recording (a 128 KB
 * chunk 8.9 ms, E305), so a part holds the main loop about half a millisecond. */
#define PART 8192u

JIM_COLD int32_t jim_hal_store_write_part(const void *data, uint32_t bytes)
{
    if (!started) {
        return -1;
    }
    if (frozen) { /* a computer has the files now: nothing more is queued */
        jim_fs_write_abort(&fs);
        return -1;
    }
    const uint32_t n = bytes < PART ? bytes : PART;
    return jim_fs_write_part(&fs, data, n) < 0 ? -1 : (int32_t)n;
}

JIM_COLD void jim_hal_store_write_abort(void)
{
    if (started) {
        jim_fs_write_abort(&fs);
    }
}

JIM_COLD int jim_hal_store_remove(const char *path)
{
    return started && !frozen ? jim_fs_remove(&fs, path) : -1;
}

JIM_COLD int jim_hal_store_protected(const char *path)
{
    return jim_fs_protected(path);
}

JIM_COLD int jim_hal_store_stream_begin(const char *path, uint32_t head_bytes)
{
    return started && !frozen ? jim_fs_stream_begin(&fs, path, head_bytes) : -1;
}

JIM_COLD int32_t jim_hal_store_stream(int handle, const void *data, uint32_t bytes)
{
    return started && handle == 0 ? jim_fs_stream(&fs, data, bytes) : -1;
}

JIM_COLD int jim_hal_store_stream_end(int handle, const void *head)
{
    return started && handle == 0 ? jim_fs_stream_end(&fs, head) : -1;
}

JIM_COLD void jim_hal_store_stream_abort(int handle)
{
    if (started && handle == 0) {
        jim_fs_stream_abort(&fs);
    }
}

JIM_COLD void jim_op1_store_stream_abort(void)
{
    if (started) {
        jim_fs_stream_abort(&fs);
    }
}

JIM_COLD int jim_hal_storage_info(jim_storage_info *out)
{
    if (!started || fs.state == JIM_FS_FAILED) {
        return -1;
    }
    out->ready = fs.state == JIM_FS_READY;
    out->simulated = 0;
    out->changes = fs.gen;
    if (!out->ready) {
        out->total_bytes = out->free_bytes = out->bad_bytes = out->reserve_bytes = 0;
        return 0;
    }
    jim_fs_space(&fs, &out->total_bytes, &out->free_bytes, &out->bad_bytes, &out->reserve_bytes);
    return 0;
}
