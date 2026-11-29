#include "jim/platform/sim.h"

#include <stddef.h>

void *memset(void *dest, int value, size_t size);
void *memcpy(void *dest, const void *src, size_t size);

/* OUTC is a simulator-only instruction: it prints one character. */
static void put_char(char c)
{
    int32_t value = c;
    __asm__ volatile("OUTC %0;" : : "d"(value));
}

void jim_sim_puts(const char *text)
{
    while (*text) {
        put_char(*text++);
    }
}

void jim_sim_put_u32(uint32_t value)
{
    char digits[10];
    int count = 0;
    do {
        digits[count++] = (char)('0' + value % 10u);
        value /= 10u;
    } while (value);
    while (count) {
        put_char(digits[--count]);
    }
}

void jim_sim_put_hex32(uint32_t value)
{
    jim_sim_puts("0x");
    for (int shift = 28; shift >= 0; shift -= 4) {
        put_char("0123456789abcdef"[(value >> shift) & 0xFu]);
    }
}

/*
 * The compiler may emit calls to these for struct copies and zeroing even in
 * freestanding code, so a bare-metal image must provide them.
 */
void *memset(void *dest, int value, size_t size)
{
    unsigned char *d = dest;
    while (size--) {
        *d++ = (unsigned char)value;
    }
    return dest;
}

void *memcpy(void *dest, const void *src, size_t size)
{
    unsigned char *d = dest;
    const unsigned char *s = src;
    while (size--) {
        *d++ = *s++;
    }
    return dest;
}
