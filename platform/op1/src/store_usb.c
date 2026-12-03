/* The store over USB: a backup and a restore (store_usb.h). */
#include "store_usb.h"

#include "jim/module.h"
#include "jim/store.h"
#include "store_ram.h"
#ifdef JIM_NAND_STORE
#include "nand_store.h"
#endif
#ifdef JIM_YAFFS_STORE
#include "yaffs_store.h"
#endif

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

JIM_COLD static uint32_t path_length(const char *path)
{
    uint32_t n = 0;
    while (path[n]) {
        n++;
    }
    return n;
}

/* ---- the backup: the stream, built from the store's table as it is read ---- */

typedef struct {
    uint32_t at, pos; /* the reply's offset in the stream; where the next piece starts */
    uint8_t *out;
    unsigned n, max;
} cursor;

/* The next piece of the stream, `len` bytes: those inside the reply copied out. */
JIM_COLD static void piece(cursor *c, const uint8_t *from, uint32_t len)
{
    while (c->n < c->max && c->at + c->n >= c->pos && c->at + c->n - c->pos < len) {
        c->out[c->n] = from[c->at + c->n - c->pos];
        c->n++;
    }
    c->pos += len;
}

/* The stream from `at` into the cursor's reply (out may be null: its length only). */
JIM_COLD static uint32_t stream(cursor *c)
{
    uint8_t head[8] = { 'J', 'B', 'K', '1' };
    uint32_t count = 0;
    const char *path;
    const uint8_t *bytes;
    uint32_t size;
    for (unsigned i = 0; i < JIM_OP1_STORE_FILES; i++) {
        count += jim_op1_store_entry(i, &path, &bytes, &size) == 0;
    }
    put32(head + 4, count);
    piece(c, head, sizeof head);
    for (unsigned i = 0; i < JIM_OP1_STORE_FILES; i++) {
        if (jim_op1_store_entry(i, &path, &bytes, &size) != 0) {
            continue;
        }
        const uint8_t length = (uint8_t)path_length(path);
        uint8_t sized[4];
        put32(sized, size);
        piece(c, &length, 1);
        piece(c, (const uint8_t *)path, length);
        piece(c, sized, 4);
        piece(c, bytes, size);
    }
    return c->pos;
}

JIM_COLD int jim_op1_store_usb_in(uint32_t at, uint8_t *out, unsigned max)
{
    if (at >= 0x80000000u && at != JIM_STORE_USB_STATUS) {
        return 0; /* past any stream (the store is a few MB), and no offset wrapping */
    }
    if (at != JIM_STORE_USB_STATUS) {
        cursor c = { at, 0, out, 0, max };
        stream(&c);
        return (int)c.n;
    }
    if (max < 24u) {
        return -1;
    }
    cursor whole = { 0, 0, out, 0, 0 };
    uint8_t *free_at;
    uint32_t free_bytes, used;
    uint8_t *table, *memory;
    uint32_t table_bytes;
    jim_op1_store_free(&free_at, &free_bytes);
    jim_op1_store_parts(&table, &table_bytes, &memory, &used);
    uint32_t sequence = 0, flags = 0;
#ifdef JIM_NAND_STORE
    sequence = jim_op1_nand_store_sequence();
    flags = (jim_op1_nand_store_saving() ? 1u : 0u) | (jim_op1_nand_store_too_big() ? 2u : 0u) | 4u;
#endif
#ifdef JIM_YAFFS_STORE
    if (jim_op1_yaffs_store_state() != JIM_YAFFS_STORE_FAILED) { /* M7: the stock area holds it */
        sequence = 0x10000u + jim_op1_yaffs_store_saves();
        flags = (jim_op1_yaffs_store_saving() || jim_op1_yaffs_store_state() != JIM_YAFFS_STORE_READY ? 1u : 0u) | 4u;
    }
#endif
    put32(out, stream(&whole));
    put32(out + 4, jim_op1_store_generation());
    put32(out + 8, sequence);
    put32(out + 12, flags);
    put32(out + 16, used);
    put32(out + 20, free_bytes);
    return 24;
}

/* ---- the restore: a file received into the store's free memory, then written in place ---- */

#if defined(__bfin__)
#define IN_SDRAM __attribute__((section(".sdram"))) /* main loop only; L1 data is full */
#else
#define IN_SDRAM
#endif

static struct {
    int open;
    uint8_t *at;         /* the free memory it goes to */
    uint32_t size, path; /* the file's bytes, then its path's */
    uint32_t received, crc, generation;
} in IN_SDRAM;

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

JIM_COLD static int commit(uint32_t want_crc)
{
    uint8_t *free_at;
    uint32_t free_bytes;
    jim_op1_store_free(&free_at, &free_bytes);
    if (!in.open || in.received != in.size + in.path || ~in.crc != want_crc || free_at != in.at ||
        jim_op1_store_generation() != in.generation) {
        return -1;
    }
    char dir[JIM_STORE_PATH_MAX + 1u];
    const uint8_t *path = in.at + in.size;
    uint32_t slash = in.path;
    for (uint32_t i = 0; i < in.path; i++) {
        dir[i] = (char)path[i];
        slash = path[i] == '/' ? i : slash;
    }
    if (slash >= in.path) {
        return -1; /* every file is in a directory */
    }
    dir[in.path] = 0;
    dir[slash] = 0;
    return jim_store_write(dir, dir + slash + 1u, in.at, in.size); /* names checked; the bytes adopted in place */
}

JIM_COLD int jim_op1_store_usb_out(uint8_t request, uint32_t at, const uint8_t *data, unsigned length)
{
    if (request == JIM_STORE_USB_BEGIN) {
        uint8_t *free_at;
        uint32_t free_bytes;
        jim_op1_store_free(&free_at, &free_bytes);
        in.open = 0;
        if (length != 5u || data[4] == 0 || data[4] > JIM_STORE_PATH_MAX || get32(data) > free_bytes ||
            free_bytes - get32(data) < data[4]) {
            return -1;
        }
        in.at = free_at;
        in.size = get32(data);
        in.path = data[4];
        in.received = 0;
        in.crc = 0xFFFFFFFFu;
        in.generation = jim_op1_store_generation();
        in.open = 1;
        return 0;
    }
    if (request == JIM_STORE_USB_CHUNK) {
        if (!in.open || at != in.received || length > in.size + in.path - in.received) {
            return -1;
        }
        for (unsigned i = 0; i < length; i++) {
            in.at[in.received + i] = data[i];
        }
        in.crc = crc32_more(in.crc, data, length);
        in.received += length;
        return 0;
    }
    if (request == JIM_STORE_USB_COMMIT) {
        const int ok = length == 4u ? commit(get32(data)) : -1;
        in.open = 0;
        return ok;
    }
    return -2;
}
