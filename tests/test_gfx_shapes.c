/* Lines and polygons (core/gfx/src/shapes.c): coverage, clipping, strips, on the host and on the Blackfin. */
#include "jim/gfx.h"
#include "support/test.h"

#define W 64
#define H 40
static jim_rgb565 pixels[W * H];
static jim_rgb565 whole[W * H];
static const jim_canvas canvas = { pixels, W, H, W, 0, 0, 0 };

#define PX(v) ((v) * JIM_SUB)

static void clear(void)
{
    jim_fill(&canvas, 0, 0, W, H, JIM_BLACK);
}

static int lit(int x, int y)
{
    return pixels[y * W + x] != JIM_BLACK;
}

/* The green channel (6 bits) as a measure of how much white covers a pixel. */
static int green(int x, int y)
{
    return (pixels[y * W + x] >> 5) & 0x3F;
}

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

/* A one-pixel line along a row's centre covers that row fully, its neighbours not at all, columns [start, end). */
static void test_horizontal(void)
{
    clear();
    jim_line(&canvas, PX(2), PX(10) + 8, PX(20), PX(10) + 8, JIM_SUB, JIM_WHITE, 256);
    CHECK_EQ_I(pixels[10 * W + 2], JIM_WHITE);
    CHECK_EQ_I(pixels[10 * W + 19], JIM_WHITE);
    CHECK(!lit(1, 10));
    CHECK(!lit(20, 10));
    CHECK(!lit(10, 9));
    CHECK(!lit(10, 11));
    /* On a row's edge, half on each. */
    clear();
    jim_line(&canvas, PX(2), PX(10), PX(20), PX(10), JIM_SUB, JIM_WHITE, 256);
    CHECK(green(10, 9) >= 30 && green(10, 9) <= 33);
    CHECK(green(10, 10) >= 30 && green(10, 10) <= 33);
}

/* At 45 degrees a one-pixel line covers about sqrt(2) pixels a column. */
static void test_diagonal_coverage(void)
{
    clear();
    jim_line(&canvas, PX(4), PX(4), PX(34), PX(34), JIM_SUB, JIM_WHITE, 256);
    for (int x = 8; x < 30; x++) {
        int sum = 0;
        for (int y = 0; y < H; y++) {
            sum += green(x, y);
        }
        CHECK(sum >= 63 * 135 / 100 && sum <= 63 * 148 / 100);
    }
    /* Steep lines take the other axis: as many rows lit as the line is tall. */
    clear();
    jim_line(&canvas, PX(10) + 8, PX(2), PX(12) + 8, PX(30), JIM_SUB, JIM_WHITE, 256);
    for (int y = 2; y < 30; y++) {
        int any = 0;
        for (int x = 0; x < W; x++) {
            any |= lit(x, y);
        }
        CHECK(any);
    }
}

/* Two segments meeting: the joint column is drawn once, so at half alpha it matches its neighbours. */
static void test_polyline_joint(void)
{
    clear();
    const jim_point line[] = { { PX(2), PX(5) + 8 }, { PX(12), PX(5) + 8 }, { PX(22), PX(5) + 8 } };
    jim_polyline(&canvas, line, 3, 0, JIM_SUB, JIM_WHITE, 128);
    CHECK_EQ_I(pixels[5 * W + 12], pixels[5 * W + 11]);
    CHECK_EQ_I(pixels[5 * W + 12], pixels[5 * W + 13]);
}

static void test_polygon(void)
{
    clear();
    const jim_point box[] = { { PX(2), PX(3) }, { PX(10), PX(3) }, { PX(10), PX(8) }, { PX(2), PX(8) } };
    jim_polygon(&canvas, box, 4, JIM_WHITE);
    int count = 0;
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            count += lit(x, y);
        }
    }
    CHECK_EQ_I(count, 8 * 5);
    CHECK(lit(2, 3) && lit(9, 7) && !lit(10, 7) && !lit(9, 8) && !lit(1, 3));
    /* A triangle: half the square, within a row's worth. */
    clear();
    const jim_point tri[] = { { PX(0), PX(0) }, { PX(32), PX(0) }, { PX(0), PX(32) } };
    jim_polygon(&canvas, tri, 3, JIM_WHITE);
    count = 0;
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            count += lit(x, y);
        }
    }
    CHECK(count >= 512 - 32 && count <= 512 + 32);
    /* A ring (even-odd): the hole stays empty. */
    clear();
    const jim_point ring[] = { { PX(0), PX(0) }, { PX(20), PX(0) }, { PX(20), PX(20) }, { PX(0), PX(20) },
                               { PX(0), PX(0) },  { PX(5), PX(5) },  { PX(5), PX(15) },  { PX(15), PX(15) },
                               { PX(15), PX(5) }, { PX(5), PX(5) } };
    jim_polygon(&canvas, ring, 10, JIM_WHITE);
    CHECK(lit(2, 10) && !lit(10, 10) && lit(17, 10));
}

static void scene(const jim_canvas *c)
{
    const jim_point tri[] = { { PX(3) + 5, PX(1) + 3 }, { PX(50), PX(12) + 7 }, { PX(9), PX(37) + 1 } };
    jim_polygon(c, tri, 3, JIM_ORANGE);
    jim_polyline(c, tri, 3, 1, 24, JIM_WHITE, 200);
    jim_line(c, PX(60), PX(2), PX(1), PX(38) + 9, 20, JIM_CYAN, 256);
    jim_line(c, PX(30) + 3, PX(0), PX(33) + 11, PX(39), 12, JIM_GREEN, 160);
}

/* Drawn in strips of 7 rows (the unit draws in strips), the picture is the same as drawn whole. */
static void test_strips(void)
{
    clear();
    scene(&canvas);
    for (int i = 0; i < W * H; i++) {
        whole[i] = pixels[i];
    }
    clear();
    for (int y = 0; y < H; y += 7) {
        const jim_canvas strip = { pixels + y * W, W, H - y < 7 ? H - y : 7, W, 0, y, 0 };
        scene(&strip);
    }
    int same = 1;
    for (int i = 0; i < W * H; i++) {
        same &= pixels[i] == whole[i];
    }
    CHECK(same);
}

/* Far off the canvas: nothing drawn, no overflow. */
static void test_far(void)
{
    clear();
    jim_line(&canvas, -30000, 5, 30000, 40, JIM_SUB, JIM_WHITE, 256);
    const jim_point far[] = { { -30000, 0 }, { 30000, 0 }, { 0, 30000 } };
    jim_polygon(&canvas, far, 3, JIM_WHITE);
    jim_line(&canvas, PX(-200), PX(-50), PX(-100), PX(-60), JIM_SUB, JIM_WHITE, 256);
    int any = 0;
    for (int i = 0; i < W * H; i++) {
        any |= pixels[i] != JIM_BLACK;
    }
    CHECK(!any);
}

int main(void)
{
    test_print("test_gfx_shapes\n");
    RUN(test_blend);
    RUN(test_horizontal);
    RUN(test_diagonal_coverage);
    RUN(test_polyline_joint);
    RUN(test_polygon);
    RUN(test_strips);
    RUN(test_far);
    return test_summary();
}
