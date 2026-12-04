/* The storage area's on-NAND format (yaffs_format.h). Portable C: no hardware. */
#include "yaffs_format.h"

#include "jim/module.h"

JIM_COLD uint32_t jim_yaffs_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

JIM_COLD void jim_yaffs_put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static unsigned parity8(unsigned v)
{
    v ^= v >> 4;
    return (0x6996u >> (v & 0xFu)) & 1u;
}

/* ---- the NFC's Hamming code (HRM 20-10): bit n = byte * 8 + bit; Pk over the bits with n & k set, Pk' the rest ---- */

static unsigned fold(uint32_t v)
{
    return (v ^ v >> 8 ^ v >> 16 ^ v >> 24) & 0xFFu;
}

JIM_COLD void jim_yaffs_hamming(const uint8_t *data, uint16_t *ecc0, uint16_t *ecc1)
{
    unsigned columns = 0, line = 0, odd = 0;
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    if (((uintptr_t)data & 3u) == 0) {
        /* A word at a time: line parity bit k is the parity of the bytes whose index has bit k, the XOR of those bytes
         * folded; bits 0-1 of the index are the byte's place in its word, bits 2-7 the word's index. */
        const uint32_t *w = (const uint32_t *)(const void *)data;
        uint32_t total = 0, acc[6] = { 0 };
        for (unsigned i = 0; i < 64u; i++) {
            const uint32_t v = w[i];
            total ^= v;
            for (unsigned k = 0; k < 6u; k++) {
                acc[k] ^= (i >> k & 1u) ? v : 0u;
            }
        }
        columns = fold(total);
        odd = parity8(columns);
        line = parity8(fold(total & 0xFF00FF00u)) | parity8(fold(total & 0xFFFF0000u)) << 1;
        for (unsigned k = 0; k < 6u; k++) {
            line |= parity8(fold(acc[k])) << (k + 2u);
        }
    } else
#endif
    for (unsigned i = 0; i < 256u; i++) {
        const unsigned d = data[i];
        columns ^= d;
        if (parity8(d)) { /* a byte's bits all share its index's bits 3-10 */
            line ^= i;
            odd ^= 1u;
        }
    }
    unsigned set = 0, clear = 0; /* P1, P2, P4 and their primes: by the bit's place in its byte */
    for (unsigned k = 0; k < 3u; k++) {
        static const uint8_t with[3] = { 0xAA, 0xCC, 0xF0 };
        set |= parity8(columns & with[k]) << k;
        clear |= parity8(columns & (uint8_t)~with[k]) << k;
    }
    const unsigned line_prime = line ^ (odd ? 0xFFu : 0u); /* the XOR of ~i over the odd bytes */
    *ecc0 = (uint16_t)((line << 3 | set) & 0x7FFu);
    *ecc1 = (uint16_t)((line_prime << 3 | clear) & 0x7FFu);
}

JIM_COLD int jim_yaffs_correct(uint8_t *data, uint16_t ecc0, uint16_t ecc1)
{
    if (ecc0 == 0xFFFFu && ecc1 == 0xFFFFu) {
        return 0; /* no ECC stored (a real one is 11 bits): op1emu's provisioning writes none */
    }
    uint16_t c0, c1;
    jim_yaffs_hamming(data, &c0, &c1);
    return jim_yaffs_correct_ecc(data, ecc0, ecc1, c0, c1);
}

JIM_COLD int jim_yaffs_correct_ecc(uint8_t *data, uint16_t ecc0, uint16_t ecc1, uint16_t c0, uint16_t c1)
{
    if (ecc0 == 0xFFFFu && ecc1 == 0xFFFFu) {
        return 0;
    }
    const unsigned d0 = (c0 ^ ecc0) & 0x7FFu, d1 = (c1 ^ ecc1) & 0x7FFu;
    if (!d0 && !d1) {
        return 0;
    }
    if ((d0 ^ d1) == 0x7FFu) { /* one data bit: it flips Pk where its index has k, Pk' where not */
        data[d0 >> 3] ^= (uint8_t)(1u << (d0 & 7u));
        return 1;
    }
    unsigned bits = 0;
    for (unsigned v = d0 | d1 << 11; v; v &= v - 1u) {
        bits++;
    }
    return bits == 1u ? 1 : -1; /* one bit of the stored ECC itself: the data is right */
}

JIM_COLD int jim_yaffs_correct_part(uint8_t *data, const uint8_t *spare, uint32_t part)
{
    const uint8_t *e = spare + 32u + 4u * part;
    return jim_yaffs_correct(data, (uint16_t)(e[0] | e[1] << 8), (uint16_t)(e[2] | e[3] << 8));
}

JIM_COLD int jim_yaffs_correct_part_ecc(uint8_t *data, const uint8_t *spare, uint32_t part, const uint16_t ecc[2])
{
    const uint8_t *e = spare + 32u + 4u * part;
    return jim_yaffs_correct_ecc(data, (uint16_t)(e[0] | e[1] << 8), (uint16_t)(e[2] | e[3] << 8),
                                 (uint16_t)(ecc[0] & 0x7FFu), (uint16_t)(ecc[1] & 0x7FFu));
}

/* ---- the tags' ECC (E121) ---- */

static void tags_parity(const uint8_t tags[16], unsigned *col, uint32_t *line, uint32_t *line_prime)
{
    unsigned columns = 0;
    *line = 0;
    *line_prime = 0;
    for (uint32_t i = 0; i < 16u; i++) {
        columns ^= tags[i];
        if (parity8(tags[i])) {
            *line ^= i;
            *line_prime ^= ~i;
        }
    }
    static const uint8_t masks[6] = { 0x55, 0xAA, 0x33, 0xCC, 0x0F, 0xF0 };
    *col = 0;
    for (unsigned b = 0; b < 6u; b++) {
        *col |= parity8(columns & masks[b]) << b;
    }
}

JIM_COLD void jim_yaffs_tags_ecc(const uint8_t tags[16], uint8_t out[12])
{
    unsigned col;
    uint32_t line, line_prime;
    tags_parity(tags, &col, &line, &line_prime);
    out[0] = (uint8_t)col;
    out[1] = out[2] = out[3] = 0xFF;
    jim_yaffs_put32(out + 4, line);
    jim_yaffs_put32(out + 8, line_prime);
}

JIM_COLD int jim_yaffs_tags_correct(uint8_t tags[16], const uint8_t ecc[12])
{
    if (ecc[0] == 0xFFu && jim_yaffs_le32(ecc + 4) == 0xFFFFFFFFu && jim_yaffs_le32(ecc + 8) == 0xFFFFFFFFu) {
        return 0; /* no ECC stored */
    }
    unsigned col;
    uint32_t line, line_prime;
    tags_parity(tags, &col, &line, &line_prime);
    const unsigned d_col = (col ^ ecc[0]) & 0x3Fu;
    const uint32_t d_line = line ^ jim_yaffs_le32(ecc + 4), d_prime = line_prime ^ jim_yaffs_le32(ecc + 8);
    if (!d_col && !d_line && !d_prime) {
        return 0;
    }
    /* one data bit (bit b of byte i): i in the line, ~i in its prime, one of each column pair */
    if ((d_line ^ d_prime) == 0xFFFFFFFFu && d_line < 16u && ((d_col ^ d_col >> 1) & 0x15u) == 0x15u) {
        const unsigned b = (d_col >> 1 & 1u) | (d_col >> 3 & 1u) << 1 | (d_col >> 5 & 1u) << 2;
        tags[d_line] ^= (uint8_t)(1u << b);
        return 1;
    }
    unsigned bits = 0;
    for (unsigned v = d_col; v; v &= v - 1u) {
        bits++;
    }
    for (uint32_t v = d_line; v; v &= v - 1u) {
        bits++;
    }
    for (uint32_t v = d_prime; v; v &= v - 1u) {
        bits++;
    }
    return bits == 1u ? 1 : -1; /* one bit of the stored ECC: the tags are right */
}

JIM_COLD int jim_yaffs_tags_of(const uint8_t *spare, jim_yaffs_tags *out)
{
    uint8_t t[16];
    for (unsigned i = 0; i < 16u; i++) {
        t[i] = spare[4u + i];
    }
    if (jim_yaffs_tags_correct(t, spare + 20) < 0) {
        return -1;
    }
    out->sequence = jim_yaffs_le32(t);
    out->object = jim_yaffs_le32(t + 4);
    out->chunk = jim_yaffs_le32(t + 8);
    out->bytes = jim_yaffs_le32(t + 12);
    return 0;
}

JIM_COLD void jim_yaffs_spare(const jim_yaffs_tags *t, const uint8_t data[JIM_YAFFS_PAGE], uint8_t spare[JIM_YAFFS_SPARE])
{
    for (uint32_t i = 0; i < JIM_YAFFS_SPARE; i++) {
        spare[i] = 0xFFu; /* byte 0, the bad-block mark, stays 0xFF */
    }
    jim_yaffs_put32(spare + 4, t->sequence);
    jim_yaffs_put32(spare + 8, t->object);
    jim_yaffs_put32(spare + 12, t->chunk);
    jim_yaffs_put32(spare + 16, t->bytes);
    jim_yaffs_tags_ecc(spare + 4, spare + 20);
    for (uint32_t k = 0; k < 8u; k++) {
        uint16_t e0, e1;
        jim_yaffs_hamming(data + 256u * k, &e0, &e1);
        spare[32u + 4u * k] = (uint8_t)e0;
        spare[33u + 4u * k] = (uint8_t)(e0 >> 8);
        spare[34u + 4u * k] = (uint8_t)e1;
        spare[35u + 4u * k] = (uint8_t)(e1 >> 8);
    }
}

JIM_COLD void jim_yaffs_header(uint8_t data[JIM_YAFFS_PAGE], uint32_t type, uint32_t parent, const char *name,
                               uint32_t size, int shrink)
{
    for (uint32_t i = 0; i < JIM_YAFFS_PAGE; i++) {
        data[i] = 0xFFu; /* the fields TE leaves unset */
    }
    jim_yaffs_put32(data, type);
    jim_yaffs_put32(data + 4, parent);
    uint32_t n = 0;
    for (; name[n] && n < JIM_YAFFS_NAME_MAX; n++) {
        data[10u + n] = (uint8_t)name[n];
    }
    for (; n < 256u; n++) {
        data[10u + n] = 0;
    }
    jim_yaffs_put32(data + 268, type == JIM_YAFFS_DIR ? 0x4180u : 0x180u); /* mode */
    for (uint32_t i = 272; i < 292u; i++) {
        data[i] = 0; /* uid, gid, the times */
    }
    jim_yaffs_put32(data + 292, type == JIM_YAFFS_FILE ? size : 0xFFFFFFFFu);
    jim_yaffs_put32(data + 460, 0); /* rdev */
    jim_yaffs_put32(data + 488, 0); /* the shadowed object (inband) */
    jim_yaffs_put32(data + 504, 0); /* shadows */
    jim_yaffs_put32(data + 508, (uint32_t)shrink);
}

JIM_COLD void jim_yaffs_header_tags(jim_yaffs_tags *t, uint32_t sequence, uint32_t id, uint32_t type, uint32_t parent,
                                    uint32_t size, int shrink)
{
    t->sequence = sequence;
    t->object = type << 28 | id;
    t->chunk = JIM_YAFFS_HEADER_FLAG | (shrink ? JIM_YAFFS_SHRINK_FLAG : 0u) | parent;
    t->bytes = type == JIM_YAFFS_FILE ? size : 0u;
}
