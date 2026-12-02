/*
 * memcpy and memset for the unit's images (M4.2): the images link no C library, and GCC calls these for struct
 * copies and zeroing it doesn't inline (at -Os it inlines fewer, and crash.c's record copies became calls). Byte
 * loops: only cold code reaches them; the audio path's copies stay inline.
 */
#include <stddef.h>

void *memcpy(void *restrict to, const void *restrict from, size_t n);
void *memset(void *to, int value, size_t n);

void *memcpy(void *restrict to, const void *restrict from, size_t n)
{
    unsigned char *t = to;
    const unsigned char *f = from;
    while (n--) {
        *t++ = *f++;
    }
    return to;
}

void *memset(void *to, int value, size_t n)
{
    unsigned char *t = to;
    while (n--) {
        *t++ = (unsigned char)value;
    }
    return to;
}
