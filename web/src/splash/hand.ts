// The hand, side on, as Bricks draws it (modules/bricks/screen.c): the fingertip at the left, the arm running up and
// to the right. Bricks holds its top brick with it; the install steps (install.ts) press the unit's keys with it.
import { f, type RGB } from "../lib/jim";

export const SKIN: RGB = [0xe8, 0xd6, 0xa8];

/** The hand's outline and its fine marks as SVG paths, placed by (gx, gy): where it holds a brick's top right corner
 * (the fingertip's pad is about (-27, -8) from it); `t` is how far down the brick's end the thumb reaches. `fill`:
 * the hand as one closed shape. */
export function handPaths(gx: number, gy: number, t: number) {
  const H = (x: number, y: number) => `${f(gx + x)} ${f(gy + y)}`;
  const C = (a: number, b: number, c: number, d: number, e: number, g: number) => `C${H(a, b)} ${H(c, d)} ${H(e, g)}`;
  const top = `M${H(-25, -5)}` + C(-30, -6, -30, -12, -24, -13) + C(-16, -14, -8, -16, -2, -19) +
    C(3, -22, 8, -24, 14, -25) + C(19, -26, 22, -26, 25, -27) + C(29, -28, 33, -29, 37, -29) +
    C(48, -31, 58, -33, 66, -35) + `L${H(124, -52)}`;
  const under = `${H(130, -30)}L${H(86, -17)}` + C(70, -13, 56, -11, 44, -10) + C(32, -9, 20, t - 4, 12, t + 4) +
    C(8, t + 7, 2, t + 5, 2, t + 1) + C(2, t - 4, 6, -2, 8, -6) + C(4, -8, -6, -6, -14, -5) + `L${H(-25, -5)}`;
  const knuckles = `M${H(66, -35)}` + C(73, -30, 80, -24, 85, -17) + `M${H(75, -38)}` + C(82, -33, 89, -27, 94, -20);
  const outline = top + `M${under}` + knuckles;
  const fill = top + `L${under}Z`; // the hand as one shape, for covering what is under it
  const marks = `M${H(-27, -10)}` + C(-25, -12, -22, -12, -20, -11) + `M${H(-6, -15)}` + C(-4, -13, -4, -11, -5, -9) +
    `M${H(24, -26)}` + C(25, -23, 24, -20, 22, -17) + `M${H(36, -29)}` + C(37, -26, 36, -23, 34, -20) +
    `M${H(5, t + 4)}` + C(8, t + 3, 10, t + 1, 11, t - 2);
  return { outline, marks, fill };
}
