/* The NAND's BCH code (platform/op1/src/bch.c, M6): every chunk encodes and reads back clean; 1 to 4 bits flipped
 * anywhere (data or parity) are corrected exactly; an erased chunk (all 0xFF, parity too) is clean; 5 flipped bits
 * are reported as uncorrectable (or, rarely and by the code's distance, as some other codeword, never silently as
 * the original with errors left). Random patterns from a fixed seed. */
#include "bch.h"
#include "support/test.h"

static uint32_t seed = 12345u;
static uint32_t next(void)
{
    seed = seed * 1103515245u + 12345u;
    return seed >> 8;
}

static uint8_t data[JIM_BCH_DATA], copy[JIM_BCH_DATA];
static uint8_t ecc[JIM_BCH_ECC], ecc_copy[JIM_BCH_ECC];

static void fresh(void)
{
    for (unsigned i = 0; i < JIM_BCH_DATA; i++) {
        data[i] = copy[i] = (uint8_t)next();
    }
    jim_bch_encode(data, ecc);
    for (unsigned i = 0; i < JIM_BCH_ECC; i++) {
        ecc_copy[i] = ecc[i];
    }
}

static int same(void)
{
    int ok = 1;
    for (unsigned i = 0; i < JIM_BCH_DATA; i++) {
        ok &= data[i] == copy[i];
    }
    for (unsigned i = 0; i < JIM_BCH_ECC; i++) {
        ok &= ecc[i] == ecc_copy[i];
    }
    return ok;
}

/* Flips `count` distinct bits among the data's 4096 and the parity's 52. */
static void flip(unsigned count)
{
    unsigned done[8];
    for (unsigned k = 0; k < count;) {
        const unsigned b = next() % (JIM_BCH_DATA * 8u + 52u);
        int again = 0;
        for (unsigned j = 0; j < k; j++) {
            again |= done[j] == b;
        }
        if (again) {
            continue;
        }
        done[k++] = b;
        if (b < JIM_BCH_DATA * 8u) {
            data[b / 8u] ^= (uint8_t)(0x80u >> (b % 8u));
        } else {
            const unsigned p = b - JIM_BCH_DATA * 8u; /* the parity's first 52 bits */
            ecc[p / 8u] ^= (uint8_t)(0x80u >> (p % 8u));
        }
    }
}

static void test_clean_and_erased(void)
{
    for (int r = 0; r < 20; r++) {
        fresh();
        CHECK_EQ_I(jim_bch_correct(data, ecc), 0);
        CHECK(same());
    }
    for (unsigned i = 0; i < JIM_BCH_DATA; i++) {
        data[i] = 0xFF;
    }
    for (unsigned i = 0; i < JIM_BCH_ECC; i++) {
        ecc[i] = 0xFF;
    }
    CHECK_EQ_I(jim_bch_correct(data, ecc), 0); /* erased NAND is a clean chunk */
    uint8_t e[JIM_BCH_ECC];
    jim_bch_encode(data, e);
    int ff = 1;
    for (unsigned i = 0; i < JIM_BCH_ECC; i++) {
        ff &= e[i] == 0xFF;
    }
    CHECK(ff); /* and encodes to all 0xFF */
}

static void test_corrects_up_to_four(void)
{
    for (unsigned count = 1; count <= 4u; count++) {
        int all = 1;
        for (int r = 0; r < 300; r++) {
            fresh();
            flip(count);
            const int got = jim_bch_correct(data, ecc);
            all &= got == (int)count && same();
        }
        CHECK(all);
    }
}

static void test_five_is_too_many(void)
{
    int miscorrected_to_original = 0, refused = 0;
    for (int r = 0; r < 300; r++) {
        fresh();
        flip(5);
        const int got = jim_bch_correct(data, ecc);
        refused += got < 0;
        miscorrected_to_original += got >= 0 && same(); /* impossible: 5 errors can't be fixed back */
    }
    CHECK_EQ_I(miscorrected_to_original, 0);
    CHECK(refused > 280); /* nearly always reported */
}

int main(void)
{
    jim_bch_init();
    RUN(test_clean_and_erased);
    RUN(test_corrects_up_to_four);
    RUN(test_five_is_too_many);
    return test_summary();
}
