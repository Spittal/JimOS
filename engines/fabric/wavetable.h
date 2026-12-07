/* Fabric's wavetables (private): five tables of eight frames, each frame a single cycle of 256 samples built from
 * harmonics, at seven band limits (mip levels). Built once, at init, into big memory. */
#ifndef FABRIC_WAVETABLE_H
#define FABRIC_WAVETABLE_H

#include <stdint.h>

#define FABRIC_TABLES 5
#define FABRIC_FRAMES 8
#define FABRIC_LEVELS 7  /* the harmonics kept: 127, 64, 32, 16, 8, 4, 2 */
#define FABRIC_LENGTH 256
#define FABRIC_HARMONICS 127
#define FABRIC_TABLE_BYTES (FABRIC_TABLES * FABRIC_FRAMES * FABRIC_LEVELS * FABRIC_LENGTH * 2u)
/* Room to work in while building: a frame's sums at every level. */
#define FABRIC_WORK_BYTES (FABRIC_LEVELS * FABRIC_LENGTH * 4u)

/* Harmonic h (1..127) of table t's frame f (0..7), Q15: the recipe the tables are built from (and the screen's
 * strings vibrate with). */
int32_t fabric_harmonic(int t, int f, int h);
/* The highest harmonic each level keeps. */
extern const uint8_t fabric_level_top[FABRIC_LEVELS];
/* Builds every table into `tables` (FABRIC_TABLE_BYTES), using `work` (FABRIC_WORK_BYTES). Cold: about 1.3 M
 * multiply-adds. */
void fabric_build(int16_t *tables, int32_t *work);
/* Frame f of table t at level l. */
static inline const int16_t *fabric_frame(const int16_t *tables, int t, int f, int l)
{
    return tables + (((t * FABRIC_FRAMES + f) * FABRIC_LEVELS + l) * FABRIC_LENGTH);
}

#endif
