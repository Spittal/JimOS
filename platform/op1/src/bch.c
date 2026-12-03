/*
 * A binary BCH code over GF(2^13), correcting 4 bits in a 512-byte chunk (M6; bch.h). Primitive polynomial
 * x^13 + x^4 + x^3 + x + 1; the generator g(x) = lcm(m1, m3, m5, m7), degree 52. The chunk's 4096 bits, first byte
 * first and each byte's top bit first, are the message m(x) (the first bit the highest degree); the parity is
 * m(x) x^52 mod g(x). Decoding: the remainder of what was read gives the syndromes S1..S8; Berlekamp-Massey gives the
 * error locator; a Chien search finds its roots, the errors' degrees.
 *
 * Erased NAND reads all 0xFF, its parity too. The stored parity is the code's XORed with that of an all-0xFF chunk
 * and with all ones, so an erased chunk is a valid one with no errors. The 4 bits after the 52 are kept at 1.
 */
#include "bch.h"

#define M 13u
#define N 8191u           /* 2^13 - 1 */
#define POLY 0x201Bu      /* x^13 + x^4 + x^3 + x + 1 */
#define T 4u
#define PARITY_BITS 52u
#define MSG_BITS (JIM_BCH_DATA * 8u)
#define MASK52 ((1ull << PARITY_BITS) - 1ull)

#if defined(__bfin__)
#define IN_SDRAM __attribute__((section(".sdram"))) /* main loop only; written by jim_bch_init */
#else
#define IN_SDRAM
#endif

static uint16_t exp_table[2u * N] IN_SDRAM; /* alpha^i, twice over so a sum of logs needs no reduction */
static uint16_t log_table[N + 1u] IN_SDRAM;
static uint64_t generator;                  /* g(x) without its x^52 term */
static uint64_t erased_key;                 /* parity(all 0xFF) ^ all ones */

static uint16_t mul(uint16_t a, uint16_t b)
{
    return a && b ? exp_table[log_table[a] + log_table[b]] : 0u;
}

/* The polynomial product of two GF(2) polynomials (bit i: x^i), of degrees adding to at most 63. */
static uint64_t poly_mul(uint64_t a, uint64_t b)
{
    uint64_t r = 0;
    for (unsigned i = 0; i < 64u && b; i++, b >>= 1) {
        if (b & 1u) {
            r ^= a << i;
        }
    }
    return r;
}

/* The minimal polynomial of alpha^k: the product of (x + alpha^(k 2^i)) over its conjugates, coefficients in GF(2). */
static uint64_t minimal(unsigned k)
{
    uint16_t c[M + 1u] = { 1 }; /* GF(2^13) coefficients, c[i] of x^i */
    unsigned degree = 0, e = k % N;
    do {
        const uint16_t root = exp_table[e];
        for (unsigned i = degree + 1u; i > 0; i--) { /* c(x) *= (x + root) */
            c[i] = (uint16_t)(c[i - 1u] ^ mul(c[i], root));
        }
        c[0] = mul(c[0], root);
        degree++;
        e = (e * 2u) % N;
    } while (e != k % N && degree < M);
    uint64_t p = 0;
    for (unsigned i = 0; i <= degree; i++) {
        p |= (uint64_t)(c[i] & 1u) << i; /* the coefficients are 0 or 1 */
    }
    return p;
}

static uint64_t remainder(const uint8_t *data)
{
    uint64_t r = 0;
    for (unsigned i = 0; i < JIM_BCH_DATA; i++) {
        for (int b = 7; b >= 0; b--) {
            const unsigned feedback = (unsigned)((r >> (PARITY_BITS - 1u)) & 1u) ^ ((data[i] >> b) & 1u);
            r = (r << 1) & MASK52;
            if (feedback) {
                r ^= generator;
            }
        }
    }
    return r;
}

void jim_bch_init(void)
{
    uint16_t x = 1;
    for (unsigned i = 0; i < N; i++) {
        exp_table[i] = exp_table[i + N] = x;
        log_table[x] = (uint16_t)i;
        x = (uint16_t)(x << 1);
        if (x & (1u << M)) {
            x ^= POLY;
        }
    }
    log_table[0] = 0;
    uint64_t g = 1;
    for (unsigned k = 1; k < 2u * T; k += 2u) {
        g = poly_mul(g, minimal(k));
    }
    generator = g & MASK52;
    uint8_t ones[JIM_BCH_DATA];
    for (unsigned i = 0; i < JIM_BCH_DATA; i++) {
        ones[i] = 0xFF;
    }
    erased_key = remainder(ones) ^ MASK52;
}

static void store(uint64_t p, uint8_t ecc[JIM_BCH_ECC])
{
    const uint64_t v = (p << 4) | 0xFu; /* 52 bits, then 4 ones */
    for (unsigned i = 0; i < JIM_BCH_ECC; i++) {
        ecc[i] = (uint8_t)(v >> (8u * (JIM_BCH_ECC - 1u - i)));
    }
}

static uint64_t load(const uint8_t ecc[JIM_BCH_ECC])
{
    uint64_t v = 0;
    for (unsigned i = 0; i < JIM_BCH_ECC; i++) {
        v = (v << 8) | ecc[i];
    }
    return v >> 4;
}

void jim_bch_encode(const uint8_t *data, uint8_t ecc[JIM_BCH_ECC])
{
    store(remainder(data) ^ erased_key, ecc);
}

int jim_bch_correct(uint8_t *data, uint8_t ecc[JIM_BCH_ECC])
{
    const uint64_t stored = load(ecc) ^ erased_key;
    const uint64_t r = stored ^ remainder(data); /* the received word's remainder mod g(x) */
    if (!r) {
        return 0;
    }
    uint16_t s[2u * T + 1u]; /* the syndromes S1..S8: r(alpha^j) */
    for (unsigned j = 1; j <= 2u * T; j++) {
        uint16_t v = 0;
        for (unsigned i = 0; i < PARITY_BITS; i++) {
            if ((r >> i) & 1u) {
                v ^= exp_table[(j * i) % N];
            }
        }
        s[j] = v;
    }
    /* Berlekamp-Massey: the error locator lambda(x), lambda[0] = 1 */
    uint16_t lambda[2u * T + 1u] = { 1 }, prev[2u * T + 1u] = { 1 };
    unsigned l = 0, shift = 1;
    uint16_t last = 1;
    for (unsigned n = 0; n < 2u * T; n++) {
        uint16_t d = s[n + 1u];
        for (unsigned i = 1; i <= l; i++) {
            d ^= mul(lambda[i], s[n + 1u - i]);
        }
        if (!d) {
            shift++;
            continue;
        }
        uint16_t saved[2u * T + 1u];
        for (unsigned i = 0; i <= 2u * T; i++) {
            saved[i] = lambda[i];
        }
        const uint16_t coef = exp_table[log_table[d] + N - log_table[last]];
        for (unsigned i = 0; i + shift <= 2u * T; i++) {
            lambda[i + shift] ^= mul(coef, prev[i]);
        }
        if (2u * l <= n) {
            l = n + 1u - l;
            for (unsigned i = 0; i <= 2u * T; i++) {
                prev[i] = saved[i];
            }
            last = d;
            shift = 1;
        } else {
            shift++;
        }
    }
    if (l > T) {
        return -1;
    }
    /* Chien search over the codeword's degrees 0 .. 52 + 4095: an error at degree i makes lambda(alpha^-i) zero */
    unsigned found = 0, where[T];
    for (unsigned i = 0; i < PARITY_BITS + MSG_BITS && found <= l; i++) {
        uint16_t v = lambda[0];
        for (unsigned k = 1; k <= l; k++) {
            if (lambda[k]) {
                v ^= exp_table[(log_table[lambda[k]] + (N - i) * k % N) % N];
            }
        }
        if (!v) {
            if (found == l) {
                return -1; /* more roots than the degree: not a codeword's errors */
            }
            where[found++] = i;
        }
    }
    if (found != l) {
        return -1; /* uncorrectable: data left as it was */
    }
    for (unsigned e = 0; e < found; e++) {
        const unsigned i = where[e];
        if (i >= PARITY_BITS) { /* a data bit: degree 52 + 4095 - its index in the stream */
            const unsigned bit = PARITY_BITS + MSG_BITS - 1u - i;
            data[bit / 8u] ^= (uint8_t)(0x80u >> (bit % 8u));
        }
    }
    uint8_t clean[JIM_BCH_ECC];
    jim_bch_encode(data, clean);
    for (unsigned i = 0; i < JIM_BCH_ECC; i++) {
        ecc[i] = clean[i];
    }
    return (int)found;
}
