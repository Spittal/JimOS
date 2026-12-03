/* A 4-bit-correcting BCH code for the NAND (M6, docs/plans/m6-storage.md): the Micron MT29F4G08ABBDA needs 4-bit ECC
 * per 528 bytes (datasheet, Error Management, Table 21), the BF524's controller gives 1 bit per 256. Main loop only. */
#ifndef JIM_OP1_BCH_H
#define JIM_OP1_BCH_H

#include <stdint.h>

#define JIM_BCH_DATA 512u /* bytes a chunk */
#define JIM_BCH_ECC 7u    /* parity bytes a chunk: 52 bits (GF(2^13), t = 4), the last 4 bits zero */

/* The tables (GF(2^13) logarithms and the generator), once, before anything else here. */
void jim_bch_init(void);
/* The parity of `data` (JIM_BCH_DATA bytes). */
void jim_bch_encode(const uint8_t *data, uint8_t ecc[JIM_BCH_ECC]);
/* Corrects `data` and `ecc` in place: the bits corrected (0-4), or -1 if there were more than it can correct (data
 * then unchanged). An erased chunk (all 0xFF, its parity too) is clean. */
int jim_bch_correct(uint8_t *data, uint8_t ecc[JIM_BCH_ECC]);

#endif
