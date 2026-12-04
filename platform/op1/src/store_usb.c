/* The storage's files over USB (store_usb.h). Over jim/hal.h's storage alone. */
#include "store_usb.h"

#include "jim/hal.h"
#include "jim/module.h"

#if defined(__bfin__)
#define IN_SDRAM __attribute__((section(".sdram"))) /* main loop only; L1 data is full */
#else
#define IN_SDRAM
#endif

#define PATH_MAX_BYTES 255u

enum { VIEW_NONE, VIEW_LIST, VIEW_FILE };

static struct {
    char path[PATH_MAX_BYTES + 1u];
    uint32_t path_bytes;
    int result, view;
    uint32_t view_bytes;
    /* the listing's place: the entry that starts at `list_at` */
    uint32_t list_index, list_at;
    /* the write */
    int writing, ending, handle;
    uint32_t size, crc, want_crc, taken;
} usb IN_SDRAM;

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

JIM_COLD static uint32_t crc32_more(uint32_t c, const uint8_t *p, unsigned n)
{
    for (unsigned i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++) {
            c = c & 1u ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        }
    }
    return c;
}

/* Entry `i` of the listed directory as the view's bytes (at most 6 + 255): their count, or 0 past the end. */
JIM_COLD static uint32_t entry_bytes(uint32_t i, uint8_t out[6u + PATH_MAX_BYTES])
{
    char name[PATH_MAX_BYTES + 1u];
    uint32_t bytes = 0;
    int is_dir = 0;
    if (jim_hal_store_list(usb.path, i, name, sizeof name, &bytes, &is_dir)) {
        return 0;
    }
    uint32_t n = 0;
    while (name[n]) {
        n++;
    }
    out[0] = (uint8_t)(is_dir != 0);
    put32(out + 1, bytes);
    out[5] = (uint8_t)n;
    for (uint32_t k = 0; k < n; k++) {
        out[6u + k] = (uint8_t)name[k];
    }
    return 6u + n;
}

JIM_COLD static int list_in(uint32_t at, uint8_t *out, unsigned max)
{
    static uint8_t entry[6u + PATH_MAX_BYTES] IN_SDRAM;
    if (at < usb.list_at) {
        usb.list_index = 0;
        usb.list_at = 0;
    }
    unsigned n = 0;
    for (;;) {
        const uint32_t len = entry_bytes(usb.list_index, entry);
        if (!len) {
            return (int)n;
        }
        if (at < usb.list_at + len) {
            while (n < max && at < usb.list_at + len) {
                out[n++] = entry[at - usb.list_at];
                at++;
            }
            if (n == max) {
                return (int)n;
            }
        }
        usb.list_at += len;
        usb.list_index++;
    }
}

JIM_COLD static void status(uint8_t *out)
{
    jim_storage_info info = { 0 };
    const int have = jim_hal_storage_info(&info) == 0;
    put32(out, (uint32_t)usb.result);
    put32(out + 4, usb.view_bytes);
    put32(out + 8, usb.taken);
    put32(out + 12, (have && info.ready ? 1u : 0u) | (usb.ending ? 2u : 0u) | (usb.writing ? 4u : 0u));
    put32(out + 16, info.total_bytes);
    put32(out + 20, info.free_bytes);
    put32(out + 24, info.bad_bytes);
    put32(out + 28, info.reserve_bytes);
}

JIM_COLD int jim_op1_store_usb_in(uint32_t at, uint8_t *out, unsigned max)
{
    if (at == JIM_STORE_USB_STATUS) {
        if (max < 32u) {
            return -1;
        }
        status(out);
        return 32;
    }
    if (usb.view == VIEW_LIST) {
        return list_in(at, out, max);
    }
    if (usb.view == VIEW_FILE) {
        const int32_t n = jim_hal_store_read(usb.path, at, out, max);
        return n < 0 ? -1 : (int)n;
    }
    return -1;
}

JIM_COLD static void write_stop(void)
{
    usb.writing = 0;
    usb.ending = 0;
}

JIM_COLD static int command(uint32_t what, const uint8_t *data, unsigned length)
{
    if (usb.writing && what != JIM_STORE_USB_END && what != JIM_STORE_USB_ABORT) {
        return -3; /* a write open: end or abort it first */
    }
    switch (what) {
    case JIM_STORE_USB_LIST: { /* (an empty directory and none at all both list nothing) */
        jim_storage_info info;
        if (jim_hal_storage_info(&info) == 0 && !info.ready) {
            return -2;
        }
        uint32_t total = 0;
        static uint8_t entry[6u + PATH_MAX_BYTES] IN_SDRAM;
        for (uint32_t i = 0, len; (len = entry_bytes(i, entry)) != 0; i++) {
            total += len;
        }
        usb.view = VIEW_LIST;
        usb.view_bytes = total;
        usb.list_index = 0;
        usb.list_at = 0;
        return 0;
    }
    case JIM_STORE_USB_READ: {
        uint8_t probe;
        const int32_t r = jim_hal_store_read(usb.path, 0, &probe, 0);
        if (r < 0) {
            return r;
        }
        uint32_t size = 0; /* the file's size: from its directory's listing */
        char dir[PATH_MAX_BYTES + 1u], name[PATH_MAX_BYTES + 1u];
        uint32_t slash = 0;
        for (uint32_t i = 0; usb.path[i]; i++) {
            slash = usb.path[i] == '/' ? i + 1u : slash;
        }
        for (uint32_t i = 0; i < slash; i++) {
            dir[i] = usb.path[i];
        }
        dir[slash ? slash - 1u : 0] = 0;
        int is_dir;
        uint32_t bytes;
        for (uint32_t i = 0; jim_hal_store_list(dir, i, name, sizeof name, &bytes, &is_dir) == 0; i++) {
            uint32_t k = 0;
            while (name[k] && name[k] == usb.path[slash + k]) {
                k++;
            }
            if (!is_dir && !name[k] && !usb.path[slash + k]) {
                size = bytes;
                break;
            }
        }
        usb.view = VIEW_FILE;
        usb.view_bytes = size;
        return 0;
    }
    case JIM_STORE_USB_WRITE:
        if (length != 8u) {
            return -1;
        }
        usb.handle = jim_hal_store_stream_begin(usb.path, 0);
        if (usb.handle < 0) {
            return jim_hal_store_protected(usb.path) ? -1 : -3;
        }
        usb.writing = 1;
        usb.ending = 0;
        usb.size = get32(data);
        usb.want_crc = get32(data + 4);
        usb.crc = 0xFFFFFFFFu;
        usb.taken = 0;
        return 0;
    case JIM_STORE_USB_END:
        if (!usb.writing || usb.ending) {
            return -1;
        }
        if (usb.taken != usb.size || ~usb.crc != usb.want_crc) {
            write_stop();
            return -1; /* given up below: the old file stays */
        }
        usb.ending = 1;
        return 0;
    case JIM_STORE_USB_ABORT:
        write_stop();
        return 0;
    case JIM_STORE_USB_REMOVE:
        return jim_hal_store_remove(usb.path);
    default:
        return -1;
    }
}

JIM_COLD int jim_op1_store_usb_out(uint8_t request, uint32_t at, const uint8_t *data, unsigned length)
{
    if (request == JIM_STORE_USB_PATH) {
        if (at == 0) {
            usb.path_bytes = 0;
            usb.view = VIEW_NONE;
        }
        if (at != usb.path_bytes || at + length > PATH_MAX_BYTES) {
            return -1;
        }
        for (unsigned i = 0; i < length; i++) {
            usb.path[at + i] = (char)data[i];
        }
        usb.path_bytes = at + length;
        usb.path[usb.path_bytes] = 0;
        return 0;
    }
    if (request == JIM_STORE_USB_COMMAND) {
        const int was_writing = usb.writing;
        usb.result = command(at & 0xFFFFu, data, length);
        if (was_writing && !usb.writing && !usb.ending) {
            jim_op1_store_stream_abort(); /* aborted, or a bad end: the old file stays */
        }
        return usb.result == 0 ? 0 : -1;
    }
    if (request == JIM_STORE_USB_DATA) {
        if (!usb.writing || usb.ending || at != usb.taken || length > usb.size - usb.taken) {
            return -1;
        }
        const int32_t took = jim_hal_store_stream(usb.handle, data, length);
        if (took < 0) {
            usb.result = -1;
            write_stop();
            jim_op1_store_stream_abort();
            return -1;
        }
        usb.crc = crc32_more(usb.crc, data, (unsigned)took);
        usb.taken += (uint32_t)took;
        usb.result = (unsigned)took == length ? 0 : -3;
        return (unsigned)took == length ? 0 : -1;
    }
    return -2;
}

JIM_COLD void jim_op1_store_usb_tick(void)
{
    if (!usb.ending) {
        return;
    }
    const int r = jim_hal_store_stream_end(usb.handle, 0);
    if (r != 1) {
        usb.result = r == 0 ? 0 : -1;
        write_stop();
    }
}
