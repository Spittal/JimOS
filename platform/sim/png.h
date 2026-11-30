/* PNG files for the simulator: written uncompressed (stored deflate blocks), so they are exact, need no zlib,
 * and the same pixels always give the same bytes. The reader reads this writer's files (and any PNG of 8-bit
 * RGB with stored blocks), for comparing against goldens. */
#ifndef JIM_SIM_PNG_H
#define JIM_SIM_PNG_H

#include <stdint.h>

/* rgb: width * height * 3 bytes, rows top first. Returns 0, or -1 (errno set). */
int jim_png_write(const char *path, int width, int height, const uint8_t *rgb);
/* Reads into *rgb (malloc'ed, the caller frees). Returns 0, -1 if the file can't be read, -2 if it isn't a PNG
 * this reader handles. */
int jim_png_read(const char *path, int *width, int *height, uint8_t **rgb);

#endif
