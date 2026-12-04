/* A NAND in memory, with the chip's and SAFETY.md S3's rules (nand_ram.h). */
#include "nand_ram.h"

#include <string.h>

#define PAGES JIM_YAFFS_PAGES

void nand_ram_init(nand_ram *n, uint8_t *mem, uint32_t held)
{
    memset(n, 0, sizeof *n);
    n->mem = mem;
    n->held = held;
    n->cut_after = -1;
    memset(mem, 0xFF, (size_t)held * PAGES * NAND_RAM_PAGE);
}

uint8_t *nand_ram_page(nand_ram *n, uint32_t block, uint32_t page)
{
    if (block < JIM_YAFFS_FIRST_BLOCK || block >= JIM_YAFFS_FIRST_BLOCK + n->held || page >= PAGES) {
        return 0;
    }
    return n->mem + ((size_t)(block - JIM_YAFFS_FIRST_BLOCK) * PAGES + page) * NAND_RAM_PAGE;
}

static int read(void *ctx, uint32_t block, uint32_t page, uint32_t column, uint8_t *out, uint32_t count)
{
    nand_ram *n = ctx;
    n->reads++;
    if (block >= JIM_YAFFS_BLOCKS || page >= PAGES || column + count > NAND_RAM_PAGE) {
        return -1;
    }
    const uint8_t *p = nand_ram_page(n, block, page);
    for (uint32_t i = 0; i < count; i++) {
        out[i] = p ? p[column + i] : (column + i == JIM_YAFFS_PAGE ? 0x00 : 0xFF); /* outside: marked bad */
    }
    return 0;
}

static int bad(nand_ram *n, uint32_t block)
{
    const uint8_t *p0 = nand_ram_page(n, block, 0), *p1 = nand_ram_page(n, block, 1);
    return !p0 || p0[JIM_YAFFS_PAGE] != 0xFF || p1[JIM_YAFFS_PAGE] != 0xFF;
}

static int powered(nand_ram *n)
{
    if (n->cut_after == 0) {
        n->cut = 1;
        return 0;
    }
    if (n->cut_after > 0) {
        n->cut_after--;
    }
    return 1;
}

static int erase(void *ctx, uint32_t block)
{
    nand_ram *n = ctx;
    if (block < JIM_YAFFS_FIRST_BLOCK || !nand_ram_page(n, block, 0) || bad(n, block)) {
        n->violations++;
        return -1;
    }
    if (!powered(n)) {
        return -1;
    }
    n->erases++;
    if (n->fail_erase && (long)n->erases == n->fail_erase) {
        return -1;
    }
    memset(nand_ram_page(n, block, 0), 0xFF, (size_t)PAGES * NAND_RAM_PAGE);
    return 0;
}

static int well_formed(const uint8_t *data, const uint8_t *spare)
{
    jim_yaffs_tags t;
    uint8_t tags[16], ecc[12];
    memcpy(tags, spare + 4, 16);
    jim_yaffs_tags_ecc(tags, ecc);
    if (memcmp(ecc, spare + 20, 12) || spare[0] != 0xFF || spare[1] != 0xFF || spare[2] != 0xFF ||
        spare[3] != 0xFF || jim_yaffs_tags_of(spare, &t)) {
        return 0;
    }
    for (uint32_t k = 0; k < 8u; k++) {
        uint16_t e0, e1;
        jim_yaffs_hamming(data + 256u * k, &e0, &e1);
        const uint8_t *e = spare + 32u + 4u * k;
        if (e0 != (e[0] | e[1] << 8) || e1 != (e[2] | e[3] << 8)) {
            return 0;
        }
    }
    return (t.object & 0x0FFFFFFFu) >= 0x10u && t.chunk != 0 && t.sequence != 0xFFFFFFFFu &&
           t.sequence != JIM_YAFFS_CHECKPOINT_SEQUENCE;
}

static int program(void *ctx, uint32_t block, uint32_t page, const uint8_t *data, const uint8_t *spare)
{
    nand_ram *n = ctx;
    uint8_t *p = nand_ram_page(n, block, page);
    if (block < JIM_YAFFS_FIRST_BLOCK || !p || bad(n, block) || !well_formed(data, spare)) {
        n->violations++;
        return -1;
    }
    for (uint32_t i = 0; i < NAND_RAM_PAGE; i++) {
        if (p[i] != 0xFF) {
            n->violations++;
            return -1;
        }
    }
    if (!powered(n)) {
        return -1;
    }
    n->programs++;
    if (n->fail_program && (long)n->programs == n->fail_program) {
        p[17] &= 0xFE; /* a failed program leaves something behind */
        return -1;
    }
    memcpy(p, data, JIM_YAFFS_PAGE);
    memcpy(p + JIM_YAFFS_PAGE, spare, JIM_YAFFS_SPARE);
    return 0;
}

static int mark_bad(void *ctx, uint32_t block)
{
    nand_ram *n = ctx;
    if (block < JIM_YAFFS_FIRST_BLOCK || !nand_ram_page(n, block, 0)) {
        n->violations++;
        return -1;
    }
    if (!powered(n)) {
        return -1;
    }
    n->marks++;
    nand_ram_page(n, block, 0)[JIM_YAFFS_PAGE] = 0;
    nand_ram_page(n, block, 1)[JIM_YAFFS_PAGE] = 0;
    return 0;
}

/* As the unit's page mode (E136): whole 256-byte parts, the ECC computed as they are read, then the spare. */
static int read_parts(void *ctx, uint32_t block, uint32_t page, uint32_t first, uint32_t count, uint8_t *out,
                      uint16_t *ecc, uint8_t *spare, uint32_t spare_n)
{
    nand_ram *n = ctx;
    if (!count || first + count > JIM_YAFFS_PAGE / 256u || (spare_n && first + count != JIM_YAFFS_PAGE / 256u) ||
        spare_n > JIM_YAFFS_SPARE) {
        n->violations++; /* the contract (yaffs_fs.h) broken */
        return -1;
    }
    n->part_reads++;
    if (read(ctx, block, page, 256u * first, out, 256u * count) ||
        (spare_n && read(ctx, block, page, JIM_YAFFS_PAGE, spare, spare_n))) {
        return -1;
    }
    n->reads -= spare_n ? 1u : 0u; /* one read */
    for (uint32_t k = 0; k < count; k++) {
        jim_yaffs_hamming(out + 256u * k, &ecc[2u * k], &ecc[2u * k + 1u]);
    }
    return 1;
}

jim_fs_flash nand_ram_flash(nand_ram *n)
{
    return (jim_fs_flash){ read, erase, program, mark_bad, n, n->core_only ? 0 : read_parts };
}

void nand_ram_put(nand_ram *n, uint32_t block, uint32_t page, uint32_t seq, uint32_t obj, uint32_t chunk,
                  uint32_t bytes, const uint8_t *data)
{
    uint8_t *p = nand_ram_page(n, block, page);
    if (data) {
        memcpy(p, data, JIM_YAFFS_PAGE);
    } else {
        memset(p, 0xFF, JIM_YAFFS_PAGE);
    }
    const jim_yaffs_tags t = { seq, obj, chunk, bytes };
    jim_yaffs_spare(&t, p, p + JIM_YAFFS_PAGE);
}

void nand_ram_header(nand_ram *n, uint32_t block, uint32_t page, uint32_t seq, uint32_t id, uint32_t type,
                     uint32_t parent, const char *name, uint32_t size)
{
    static uint8_t h[JIM_YAFFS_PAGE];
    const int removed = parent == JIM_YAFFS_DELETED;
    jim_yaffs_header(h, type, parent, name, size, removed);
    jim_yaffs_tags t;
    jim_yaffs_header_tags(&t, seq, id, type, parent, size, removed);
    nand_ram_put(n, block, page, seq, t.object, t.chunk, t.bytes, h);
}

uint32_t nand_ram_hash(nand_ram *n, uint32_t a, uint32_t b)
{
    uint32_t h = 0x811C9DC5u;
    for (uint32_t k = a; k <= b; k++) {
        for (uint32_t p = 0; p < PAGES; p++) {
            const uint8_t *q = nand_ram_page(n, k, p);
            for (uint32_t i = 0; q && i < NAND_RAM_PAGE; i++) {
                h = (h ^ q[i]) * 0x01000193u;
            }
        }
    }
    return h;
}
