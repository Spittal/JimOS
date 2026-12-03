/*
 * The RAM store (store_ram.c) kept on the NAND as snapshots (M6 stage 3, docs/plans/m6-storage.md; the owner chose
 * this design, 2026-12-03). JimOS's region (blocks 80-131, nand_write.h) is two areas of 26 blocks. A snapshot goes
 * to the area not holding the newest: its header's block erased first (the old snapshot there no longer whole), the
 * blocks the payload needs, then the store's file table and used memory page by
 * page in ascending order (each 512 bytes with its BCH parity in the spare), then last a header on the area's last
 * good page: magic, sequence, sizes, a checksum of the payload and one of the header. A snapshot without its header
 * (a power cut mid-save) is never read, so the previous one stays the newest. A change to the store during a save
 * abandons it; the next quiet moment starts again.
 *
 * A block with a bad-block mark is skipped (the same marks read when saving and loading, so the layout agrees); an
 * erase or program that fails abandons the save. Nothing here writes a mark.
 */
#include "nand_store.h"

#include "bch.h"
#include "nand_read.h"
#include "nand_write.h"
#include "store_ram.h"

#define AREA_BLOCKS 26u
#define QUIET_MS 2000u
#define MAGIC 0x4A4D5331u /* "JMS1" */
#define CHUNKS (JIM_NAND_PAGE / JIM_BCH_DATA)

#if defined(__bfin__)
#define IN_SDRAM __attribute__((section(".sdram")))
#else
#define IN_SDRAM
#endif

static uint8_t page[JIM_NAND_PAGE + JIM_NAND_SPARE] IN_SDRAM;
static uint8_t spare[JIM_NAND_SPARE];

static struct {
    uint32_t sequence;   /* the newest snapshot's (0: none) */
    unsigned area;       /* where it is */
    uint32_t saved_gen;  /* the store's generation it holds */
    uint32_t changed_at; /* ms: when the store was seen to change */
    uint32_t seen_gen;
    int too_big;         /* the newest version of the store didn't fit the area, so it wasn't saved */
    /* a save in progress */
    int saving;
    unsigned target, step;
    uint32_t gen, payload, pages, done;
    uint8_t good[AREA_BLOCKS];
    unsigned good_count;
} st;

typedef struct {
    uint32_t magic, sequence, table_bytes, data_bytes, payload_sum, header_sum;
} header_t;

static uint32_t fnv(uint32_t h, const uint8_t *p, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        h = (h ^ p[i]) * 0x01000193u;
    }
    return h;
}

static int marked(uint32_t block)
{
    uint8_t s0[JIM_NAND_SPARE], s1[JIM_NAND_SPARE];
    if (jim_nand_read(block, 0, JIM_NAND_PAGE, s0, sizeof s0) || jim_nand_read(block, 1, JIM_NAND_PAGE, s1, sizeof s1)) {
        return 1;
    }
    return s0[0] != 0xFFu || s0[63] != 0xFFu || s1[63] != 0xFFu;
}

/* The area's good blocks, in order. */
static unsigned good_blocks(unsigned area, uint8_t *out)
{
    unsigned n = 0;
    for (unsigned i = 0; i < AREA_BLOCKS; i++) {
        const uint32_t b = JIM_NAND_REGION_FIRST + area * AREA_BLOCKS + i;
        if (!marked(b)) {
            out[n++] = (uint8_t)(b - JIM_NAND_REGION_FIRST);
        }
    }
    return n;
}

/* The k-th payload page's place: the good blocks' pages in order; the header is the last good page. */
static void place(const uint8_t *good, uint32_t k, uint32_t *block, uint32_t *pg)
{
    *block = JIM_NAND_REGION_FIRST + good[k / JIM_NAND_PAGES];
    *pg = k % JIM_NAND_PAGES;
}

/* The payload's bytes from `offset`: the file table, then the used memory; 0xFF past its end. */
static void payload_bytes(uint32_t offset, uint8_t *out, uint32_t n)
{
    uint8_t *table, *memory;
    uint32_t table_bytes, used;
    jim_op1_store_parts(&table, &table_bytes, &memory, &used);
    for (uint32_t i = 0; i < n; i++, offset++) {
        out[i] = offset < table_bytes ? table[offset] : offset < table_bytes + used ? memory[offset - table_bytes] : 0xFFu;
    }
}

static void protect(void) /* the page's parity into its spare: chunk k at 8 + 8k; bytes 0 and 63 stay 0xFF */
{
    for (unsigned i = 0; i < JIM_NAND_SPARE; i++) {
        spare[i] = 0xFF;
    }
    for (unsigned k = 0; k < CHUNKS; k++) {
        jim_bch_encode(&page[k * JIM_BCH_DATA], &spare[8u + 8u * k]);
    }
}

/* A page read and corrected into `page`: 0, or -1 (unreadable, or more errors than the code corrects). */
static int read_page(uint32_t block, uint32_t pg)
{
    if (jim_nand_read(block, pg, 0, page, JIM_NAND_PAGE + JIM_NAND_SPARE)) {
        return -1;
    }
    for (unsigned k = 0; k < CHUNKS; k++) {
        if (jim_bch_correct(&page[k * JIM_BCH_DATA], &page[JIM_NAND_PAGE + 8u + 8u * k]) < 0) {
            return -1;
        }
    }
    return 0;
}

/* An area's header, if it holds a whole one. */
static int read_header(unsigned area, header_t *h, uint8_t *good, unsigned *count)
{
    *count = good_blocks(area, good);
    if (!*count) {
        return -1;
    }
    if (read_page(JIM_NAND_REGION_FIRST + good[*count - 1u], JIM_NAND_PAGES - 1u)) {
        return -1;
    }
    uint8_t *b = page;
    for (unsigned i = 0; i < sizeof *h; i++) {
        ((uint8_t *)h)[i] = b[i];
    }
    return h->magic == MAGIC && h->header_sum == fnv(0x811C9DC5u, page, 5u * sizeof(uint32_t)) ? 0 : -1;
}

static int load_area(unsigned area, const header_t *h, const uint8_t *good)
{
    uint8_t *table, *memory;
    uint32_t table_bytes, used;
    jim_op1_store_parts(&table, &table_bytes, &memory, &used);
    if (h->table_bytes != table_bytes) {
        return -1; /* another JimOS's table: not this one's (a format change would bump the magic) */
    }
    const uint32_t total = h->table_bytes + h->data_bytes;
    uint32_t sum = 0x811C9DC5u;
    for (uint32_t k = 0, offset = 0; offset < total; k++, offset += JIM_NAND_PAGE) {
        uint32_t block, pg;
        place(good, k, &block, &pg);
        if (read_page(block, pg)) {
            return -1;
        }
        const uint32_t n = total - offset < JIM_NAND_PAGE ? total - offset : JIM_NAND_PAGE;
        for (uint32_t i = 0; i < n; i++) {
            const uint32_t at = offset + i;
            if (at < table_bytes) {
                table[at] = page[i];
            } else {
                memory[at - table_bytes] = page[i];
            }
        }
        sum = fnv(sum, page, n);
    }
    (void)area;
    return sum == h->payload_sum ? jim_op1_store_loaded(h->data_bytes) : -1;
}

int jim_op1_nand_store_load(void)
{
    header_t h[2];
    uint8_t good[2][AREA_BLOCKS];
    unsigned count[2];
    const int ok[2] = { read_header(0, &h[0], good[0], &count[0]) == 0, read_header(1, &h[1], good[1], &count[1]) == 0 };
    st.saved_gen = st.seen_gen = jim_op1_store_generation();
    if (!ok[0] && !ok[1]) {
        return 1; /* nothing saved yet */
    }
    const unsigned newest = ok[0] && ok[1] ? (h[1].sequence > h[0].sequence ? 1u : 0u) : ok[1] ? 1u : 0u;
    const unsigned order[2] = { newest, 1u - newest };
    for (unsigned i = 0; i < 2u; i++) { /* the newest; if it won't read, the other */
        const unsigned a = order[i];
        if (ok[a] && load_area(a, &h[a], good[a]) == 0) {
            st.sequence = h[a].sequence > h[1u - a].sequence || !ok[1u - a] ? h[a].sequence : h[1u - a].sequence;
            st.area = a;
            st.saved_gen = st.seen_gen = jim_op1_store_generation();
            return 0;
        }
    }
    return -1;
}

static void abandon(void)
{
    st.saving = 0;
}

void jim_op1_nand_store_tick(uint32_t now_ms)
{
    const uint32_t gen = jim_op1_store_generation();
    if (gen != st.seen_gen) {
        st.seen_gen = gen;
        st.changed_at = now_ms;
        if (st.saving) {
            abandon(); /* the store moved under the save: start again once it's quiet */
        }
    }
    if (!st.saving) {
        if (gen == st.saved_gen || now_ms - st.changed_at < QUIET_MS) {
            return;
        }
        uint8_t *table, *memory;
        uint32_t table_bytes, used;
        jim_op1_store_parts(&table, &table_bytes, &memory, &used);
        st.target = st.sequence ? 1u - st.area : 0u;
        st.good_count = good_blocks(st.target, st.good);
        st.payload = table_bytes + used;
        st.pages = (st.payload + JIM_NAND_PAGE - 1u) / JIM_NAND_PAGE;
        if (st.good_count == 0 || st.pages + 1u > st.good_count * JIM_NAND_PAGES) {
            st.saved_gen = gen; /* it doesn't fit: not saved (the RAM store keeps it until restart) */
            st.too_big = 1;
            return;
        }
        st.too_big = 0;
        st.gen = gen;
        st.step = 0;
        st.done = 0;
        st.saving = 1;
        return;
    }
    if (st.step <= st.good_count) { /* erase, a block a pass: the header's (the last) first, so the old snapshot here
                                     * is no longer whole from the start; then those the payload needs */
        const unsigned needed = (st.pages + JIM_NAND_PAGES - 1u) / JIM_NAND_PAGES;
        const unsigned last = st.good_count - 1u;
        if (st.step == 0) {
            if (jim_nand_erase(JIM_NAND_REGION_FIRST + st.good[last])) {
                abandon();
                return;
            }
            st.step = 1;
            return;
        }
        const unsigned i = st.step - 1u;
        if (i < needed && i != last && jim_nand_erase(JIM_NAND_REGION_FIRST + st.good[i])) {
            abandon();
            return;
        }
        st.step = i + 1u < needed && i + 1u != last ? st.step + 1u : st.good_count + 1u;
        return;
    }
    if (st.done < st.pages) { /* the payload, a page a pass */
        payload_bytes(st.done * JIM_NAND_PAGE, page, JIM_NAND_PAGE);
        protect();
        uint32_t block, pg;
        place(st.good, st.done, &block, &pg);
        if (jim_nand_program(block, pg, page, spare)) {
            abandon();
            return;
        }
        st.done++;
        return;
    }
    /* the header, last: from now on this snapshot is the newest */
    uint8_t *table, *memory;
    uint32_t table_bytes, used;
    jim_op1_store_parts(&table, &table_bytes, &memory, &used);
    uint32_t sum = 0x811C9DC5u;
    for (uint32_t offset = 0; offset < st.payload; offset += JIM_NAND_PAGE) {
        const uint32_t n = st.payload - offset < JIM_NAND_PAGE ? st.payload - offset : JIM_NAND_PAGE;
        payload_bytes(offset, page, n);
        sum = fnv(sum, page, n);
    }
    header_t h = { MAGIC, st.sequence + 1u, table_bytes, used, sum, 0 };
    for (unsigned i = 0; i < JIM_NAND_PAGE; i++) {
        page[i] = 0xFF;
    }
    for (unsigned i = 0; i < sizeof h; i++) {
        page[i] = ((const uint8_t *)&h)[i];
    }
    h.header_sum = fnv(0x811C9DC5u, page, 5u * sizeof(uint32_t));
    for (unsigned i = 0; i < sizeof h; i++) {
        page[i] = ((const uint8_t *)&h)[i];
    }
    protect();
    if (jim_nand_program(JIM_NAND_REGION_FIRST + st.good[st.good_count - 1u], JIM_NAND_PAGES - 1u, page, spare)) {
        abandon();
        return;
    }
    st.sequence = h.sequence;
    st.area = st.target;
    st.saved_gen = st.gen;
    st.saving = 0;
}

int jim_op1_nand_store_saving(void)
{
    return st.saving;
}

uint32_t jim_op1_nand_store_sequence(void)
{
    return st.sequence;
}

int jim_op1_nand_store_too_big(void)
{
    return st.too_big;
}

int jim_op1_nand_store_retire_step(void)
{
    static uint32_t next;
    if (st.sequence == 0 && next == 0) {
        return 0; /* nothing there (an install erased it, or retired already) */
    }
    if (next == 0) {
        next = JIM_NAND_REGION_FIRST;
        st.saving = 0;
    }
    (void)jim_nand_erase(next); /* a marked block is refused: left as it is */
    if (++next > JIM_NAND_REGION_LAST) {
        next = 0;
        st.sequence = 0;
        return 0;
    }
    return 1;
}
