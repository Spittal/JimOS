/*
 * The high 32 bits of a 32 x 32-bit unsigned product. GCC calls this for divisions by constants in code compiled
 * for size (-Os), and this toolchain's libgcc lacks it (M4.2). Cold code only (screens, the shell); four 16 x 16
 * products, no 64-bit arithmetic.
 */
#include <stdint.h>

unsigned int __umulsi3_highpart(unsigned int a, unsigned int b);

unsigned int __umulsi3_highpart(unsigned int a, unsigned int b)
{
    const uint32_t al = a & 0xFFFFu, ah = a >> 16, bl = b & 0xFFFFu, bh = b >> 16;
    const uint32_t ll = al * bl, lh = al * bh, hl = ah * bl, hh = ah * bh;
    const uint32_t mid = (ll >> 16) + (lh & 0xFFFFu) + (hl & 0xFFFFu);
    return hh + (lh >> 16) + (hl >> 16) + (mid >> 16);
}
