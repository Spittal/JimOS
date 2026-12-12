/*
 * Where the core's main-loop data goes on the unit: SDRAM, not L1 (L1 data is for the audio path, and nearly full:
 * E88). `.sdram` is not loaded from the image; it is zeroed at start (op1.ld, E188). Elsewhere: ordinary data.
 * Inside core/os.
 */
#ifndef JIM_OS_SDRAM_H
#define JIM_OS_SDRAM_H

#if defined(__bfin__)
#define MAIN_LOOP_DATA __attribute__((section(".sdram")))
#else
#define MAIN_LOOP_DATA
#endif

#endif
