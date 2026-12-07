/* The colour mix (jim_blend, core/gfx/src/gfx.c), on the host and on the Blackfin. Lines and shapes: test_gfx_path.c. */
#include "jim/gfx.h"
#include "support/test.h"

static void test_blend(void)
{
    jim_rgb565 p = JIM_BLACK;
    jim_blend(&p, JIM_WHITE, 0);
    CHECK_EQ_I(p, JIM_BLACK);
    jim_blend(&p, JIM_WHITE, 256);
    CHECK_EQ_I(p, JIM_WHITE);
    p = JIM_BLACK;
    jim_blend(&p, JIM_WHITE, 128);
    CHECK_EQ_I(p, 0x7BEF); /* half: each channel 15 of 31 (green 31 of 63) */
    p = JIM_RED;
    jim_blend(&p, JIM_BLUE, 256 - 8); /* nearly all blue: red's lane doesn't leak into green */
    CHECK_EQ_I((p >> 5) & 0x3F, 0);
}

int main(void)
{
    test_print("test_gfx_blend\n");
    RUN(test_blend);
    return test_summary();
}
